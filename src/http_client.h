#ifndef HTTP_CLIENT_H
#define HTTP_CLIENT_H

#include <string>
#include <map>
#include <optional>

struct HttpHeaders {
    std::map<std::string, std::string> kv; // ключи в нижнем регистре
};

struct DownloadResult {
    std::string url;
    int status_code = 0;
    std::string saved_path;      // путь до сохранённого файла (если скачали)
    std::string filename_used;   // финальное имя файла
    std::string error;           // текст ошибки (если есть)
};

DownloadResult download_to_file(const std::string& url,
                                const std::string& out_dir);

#endif
