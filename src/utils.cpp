#include "utils.h"
#include "logger.h"
#include <fstream>
#include <sstream>
#include <algorithm>
#include <cctype>
#include <vector>
#include <sys/stat.h>
#include <unordered_set>
#include <mutex>

#if __has_include(<filesystem>)
  #include <filesystem>
  namespace fs = std::filesystem;
#else
  #error "C++17 filesystem is required"
#endif

namespace utils {
    static std::mutex g_name_mtx;
    static std::unordered_set<std::string> g_in_use;

    std::vector<std::string> readUrls(const std::string& filename) {
        std::vector<std::string> urls;
        std::ifstream file(filename);
        if (!file.is_open()) {
            logger::error("Не удалось открыть файл: " + filename);
            return urls;
        }
        std::string line;
        while (std::getline(file, line)) {
            if (!line.empty()) urls.push_back(line);
        }
        logger::info("Прочитано URL: " + std::to_string(urls.size()));
        return urls;
    }

    bool ensure_directory(const std::string& dir) {
        std::error_code ec;
        if (dir.empty()) return false;
        if (fs::exists(dir, ec)) return fs::is_directory(dir, ec);
        return fs::create_directories(dir, ec);
    }

    static bool is_reserved_windows_name(const std::string& base_no_ext) {
    #ifdef _WIN32
        static const char* names[] = {
            "CON","PRN","AUX","NUL",
            "COM1","COM2","COM3","COM4","COM5","COM6","COM7","COM8","COM9",
            "LPT1","LPT2","LPT3","LPT4","LPT5","LPT6","LPT7","LPT8","LPT9"
        };
        for (auto* n: names) {
            if (_stricmp(base_no_ext.c_str(), n) == 0) return true;
        }
    #endif
        return false;
    }

    std::string sanitize_filename(const std::string& name) {
        std::string s = name;
        // Трим пробельные в начале/конце
        while (!s.empty() && std::isspace((unsigned char)s.front())) s.erase(s.begin());
        while (!s.empty() && std::isspace((unsigned char)s.back())) s.pop_back();
        if (s.empty()) return "file";

        // Разделим на имя и расширение
        std::string base = s, ext;
        auto dot = s.find_last_of('.');
        if (dot != std::string::npos && dot != 0) {
            base = s.substr(0, dot);
            ext = s.substr(dot); // включая точку
        }

        // Запрещённые символы
        auto sanitize = [](std::string& t) {
            const std::string bad = "<>:\"/\\|?*\r\n\t";
            for (char& c : t) {
                unsigned char uc = (unsigned char)c;
                if (uc < 32 || bad.find(c) != std::string::npos) c = '_';
            }
        };
        sanitize(base);
        sanitize(ext);

#ifdef _WIN32
        // Windows не любит имена, заканчивающиеся точкой или пробелом
        while (!base.empty() && (base.back()==' ' || base.back()=='.')) base.pop_back();
        if (base.empty()) base = "file";
        if (is_reserved_windows_name(base)) base = "_" + base;
#endif

        // Ограничим длину (255 - небольшой запас под (N) и расширение)
        const size_t maxlen = 240;
        if (base.size() > maxlen) base.erase(maxlen);
        // если расширение слишком длинное, подрезаем
        if (ext.size() > 20) ext.erase(20);

        return base + ext;
    }

    bool file_exists(const std::string& fullpath) {
        std::error_code ec;
        return fs::exists(fullpath, ec) && fs::is_regular_file(fullpath, ec);
    }

    std::string unique_path(const std::string& dir, const std::string& filename) {
        fs::path d(dir);
        fs::path f(filename);
        std::string base = f.stem().string();
        std::string ext = f.extension().string();

        fs::path candidate = d / (base + ext);
        int i = 1;
        while (file_exists(candidate.string())) {
            candidate = d / (base + "(" + std::to_string(i) + ")" + ext);
            ++i;
        }
        return candidate.string();
    }

    std::string filename_from_url_path(const std::string& path) {
        if (path.empty() || path == "/") return "index.html";
        auto pos = path.find_last_of('/');
        std::string tail = (pos == std::string::npos) ? path : path.substr(pos + 1);
        if (tail.empty()) return "index.html";
        return tail;
    }

    std::optional<std::string> filename_from_content_disposition(const std::string& cd) {
        auto p = cd.find("filename=");
        if (p == std::string::npos) return std::nullopt;
        std::string v = cd.substr(p + 9);
        if (!v.empty() && v[0] == '\"') {
            auto q = v.find('\"', 1);
            if (q != std::string::npos) return v.substr(1, q - 1);
        } else {
            auto sc = v.find(';');
            std::string t = (sc == std::string::npos) ? v : v.substr(0, sc);
            while (!t.empty() && std::isspace((unsigned char)t.front())) t.erase(t.begin());
            while (!t.empty() && std::isspace((unsigned char)t.back())) t.pop_back();
            if (!t.empty()) return t;
        }
        return std::nullopt;
    }

    std::string reserve_unique_path(const std::string& dir, const std::string& filename) {
        fs::path d(dir);
        fs::path f(filename);
        std::string base = f.stem().string();
        std::string ext  = f.extension().string();

        std::lock_guard<std::mutex> lk(g_name_mtx);
        int i = 0;
        for (;;) {
            fs::path candidate = d / (i == 0 ? (base + ext) : (base + "(" + std::to_string(i) + ")" + ext));
            const std::string full = candidate.string();
            if (!file_exists(full) && g_in_use.find(full) == g_in_use.end()) {
                g_in_use.insert(full);
                return full;
            }
            ++i;
        }
    }

    void release_reserved_path(const std::string& fullpath) {
        std::lock_guard<std::mutex> lk(g_name_mtx);
        g_in_use.erase(fullpath);
    }

}
