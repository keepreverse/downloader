#include "http_client.h"
#include "logger.h"
#include "utils.h"

#include <openssl/ssl.h>
#include <boost/asio.hpp>
#include <boost/asio/ssl.hpp>
#include <algorithm>
#include <filesystem>
#include <regex>
#include <sstream>
#include <fstream>

#ifdef _WIN32
  #include <string.h>   // _stricmp
#else
  #include <strings.h>  // strcasecmp
#endif

using boost::asio::ip::tcp;
namespace ssl = boost::asio::ssl;
namespace fs = std::filesystem;

struct ParsedUrl {
    std::string scheme; // http / https
    std::string host;
    std::string port;
    std::string target; // path + query
};

static bool parse_url(const std::string& url, ParsedUrl& u) {
    // Поддержка http/https, порт опционален
    // Пример: https://example.com:8443/path?q=1
    static const std::regex re(R"(^(https?)://([^/:]+)(?::(\d+))?(\/.*)?$)", std::regex::icase);
    std::smatch m;
    if (!std::regex_match(url, m, re)) return false;
    u.scheme = m[1].str();
    for (auto& c : u.scheme) c = (char)tolower(c);
    u.host   = m[2].str();
    u.port   = m[3].matched ? m[3].str() : (u.scheme == "https" ? "443" : "80");
    u.target = m[4].matched ? m[4].str() : "/";
    return true;
}

static void to_lower_inplace(std::string& s) {
    for (auto& c : s) c = (char)tolower((unsigned char)c);
}

static bool read_headers(boost::asio::ip::tcp::socket& socket, std::string& header_blob, std::string& leftovers, boost::system::error_code& ec) {
    boost::asio::streambuf buf;
    std::size_t n = boost::asio::read_until(socket, buf, "\r\n\r\n", ec);
    if (ec) return false;

    std::istream is(&buf);

    // читаем ровно n байт заголовков (включая \r\n\r\n) в header_blob
    header_blob.resize(n);
    is.read(&header_blob[0], (std::streamsize)n);

    // всё, что осталось в streambuf после заголовков, это начало тела
    std::ostringstream oss;
    oss << is.rdbuf();
    leftovers = oss.str();
    return true;
}

static bool read_headers_ssl(ssl::stream<tcp::socket>& stream, std::string& header_blob, std::string& leftovers, boost::system::error_code& ec)
{
    boost::asio::streambuf buf;
    std::size_t n = boost::asio::read_until(stream, buf, "\r\n\r\n", ec);
    if (ec) return false;

    std::istream is(&buf);

    // читаем ровно n байт заголовков (включая \r\n\r\n) в header_blob
    header_blob.resize(n);
    is.read(&header_blob[0], static_cast<std::streamsize>(n));

    // всё, что осталось в буфере после заголовков — это начало тела
    std::ostringstream oss;
    oss << is.rdbuf();
    leftovers = oss.str();
    return true;
}


static void parse_header_lines(const std::string& header_blob, int& status, std::map<std::string,std::string>& headers) {
    std::istringstream hs(header_blob);
    std::string status_line;
    std::getline(hs, status_line);
    // Пример: HTTP/1.1 200 OK
    {
        std::istringstream sl(status_line);
        std::string httpver; sl >> httpver >> status;
    }
    std::string line;
    while (std::getline(hs, line)) {
        if (!line.empty() && line.back()=='\r') line.pop_back();
        if (line.empty()) continue;
        auto sep = line.find(':');
        if (sep == std::string::npos) continue;
        std::string k = line.substr(0, sep);
        std::string v = line.substr(sep+1);
        if (!v.empty() && v.front()==' ') v.erase(0,1);
        to_lower_inplace(k);
        headers[k] = v;
    }
}

static std::string choose_filename(const std::map<std::string,std::string>& headers, const ParsedUrl& pu) {
    auto it = headers.find("content-disposition");
    if (it != headers.end()) {
        std::string cd = it->second;
        std::string cd_low = cd; for (auto& c: cd_low) c = (char)tolower(c);
        if (cd_low.find("attachment") != std::string::npos) {
            if (auto opt = utils::filename_from_content_disposition(cd)) {
                if (!opt->empty()) return utils::sanitize_filename(*opt);
            }
        }
    }
    // иначе — из URL-пути
    return utils::sanitize_filename(utils::filename_from_url_path(pu.target));
}

static bool write_chunked_to_file(boost::asio::ip::tcp::socket& socket, std::ofstream& out, std::string leftovers, boost::system::error_code& ec) {
    // В leftovers может уже лежать часть тела
    std::string buf = std::move(leftovers);

    auto read_line = [&](std::string& line)->bool {
        // читаем строку до \r\n
        line.clear();
        for (;;) {
            auto pos = buf.find("\r\n");
            if (pos != std::string::npos) {
                line = buf.substr(0, pos);
                buf.erase(0, pos + 2);
                return true;
            }
            char tmp[4096];
            std::size_t n = socket.read_some(boost::asio::buffer(tmp), ec);
            if (ec) return false;
            buf.append(tmp, tmp + n);
        }
    };

    for (;;) {
        std::string line;
        if (!read_line(line)) return false;
        // строка с размером чанка (hex)
        std::istringstream iss(line);
        std::size_t chunk_size = 0;
        iss >> std::hex >> chunk_size;
        if (chunk_size == 0) {
            // дочитываем завершающую пустую строку
            // возможно, ещё есть трейлеры; для простоты — считаем, что пустая строка
            // уже в буфере или дочитаем
            // читаем CRLF после нулевого чанка (если не остался)
            if (buf.size() < 2) {
                char tmp[2];
                std::size_t n = boost::asio::read(socket, boost::asio::buffer(tmp, 2), ec);
                if (ec) return false;
                buf.append(tmp, tmp+n);
            }
            // не строго проверяем трейлеры
            return true;
        }

        // гарантируем, что в buf есть chunk_size байт + CRLF
        while (buf.size() < chunk_size + 2) {
            char tmp[4096];
            std::size_t n = socket.read_some(boost::asio::buffer(tmp), ec);
            if (ec) return false;
            buf.append(tmp, tmp+n);
        }
        out.write(buf.data(), (std::streamsize)chunk_size);
        buf.erase(0, chunk_size + 2); // удалить данные и завершающий \r\n
    }
}

static bool write_chunked_to_file_ssl(ssl::stream<tcp::socket>& stream, std::ofstream& out, std::string leftovers, boost::system::error_code& ec) {
    std::string buf = std::move(leftovers);

    auto read_line = [&](std::string& line)->bool {
        line.clear();
        for (;;) {
            auto pos = buf.find("\r\n");
            if (pos != std::string::npos) {
                line = buf.substr(0, pos);
                buf.erase(0, pos + 2);
                return true;
            }
            char tmp[4096];
            std::size_t n = stream.read_some(boost::asio::buffer(tmp), ec);
            if (ec) return false;
            buf.append(tmp, tmp + n);
        }
    };

    for (;;) {
        std::string line;
        if (!read_line(line)) return false;
        std::istringstream iss(line);
        std::size_t chunk_size = 0;
        iss >> std::hex >> chunk_size;
        if (chunk_size == 0) {
            if (buf.size() < 2) {
                char tmp[2];
                std::size_t n = boost::asio::read(stream, boost::asio::buffer(tmp, 2), ec);
                if (ec) return false;
                buf.append(tmp, tmp+n);
            }
            return true;
        }
        while (buf.size() < chunk_size + 2) {
            char tmp[4096];
            std::size_t n = stream.read_some(boost::asio::buffer(tmp), ec);
            if (ec) return false;
            buf.append(tmp, tmp+n);
        }
        out.write(buf.data(), (std::streamsize)chunk_size);
        buf.erase(0, chunk_size + 2);
    }
}

static bool write_length_to_file(boost::asio::ip::tcp::socket& socket, std::ofstream& out, std::string leftovers, std::size_t total, boost::system::error_code& ec) {
    // leftovers может уже содержать начало тела
    std::size_t written = 0;
    if (!leftovers.empty()) {
        std::size_t w = std::min<std::size_t>(leftovers.size(), total);
        out.write(leftovers.data(), (std::streamsize)w);
        written += w;
    }
    char buf[8192];
    while (written < total) {
        std::size_t to_read = std::min<std::size_t>(sizeof(buf), total - written);
        std::size_t n = boost::asio::read(socket, boost::asio::buffer(buf, to_read), ec);
        if (ec) return false;
        out.write(buf, (std::streamsize)n);
        written += n;
    }
    return true;
}

static bool write_length_to_file_ssl(ssl::stream<tcp::socket>& stream, std::ofstream& out, std::string leftovers, std::size_t total, boost::system::error_code& ec) {
    std::size_t written = 0;
    if (!leftovers.empty()) {
        std::size_t w = std::min<std::size_t>(leftovers.size(), total);
        out.write(leftovers.data(), (std::streamsize)w);
        written += w;
    }
    char buf[8192];
    while (written < total) {
        std::size_t to_read = std::min<std::size_t>(sizeof(buf), total - written);
        std::size_t n = boost::asio::read(stream, boost::asio::buffer(buf, to_read), ec);
        if (ec) return false;
        out.write(buf, (std::streamsize)n);
        written += n;
    }
    return true;
}

static bool write_until_close(boost::asio::ip::tcp::socket& socket, std::ofstream& out, std::string leftovers, boost::system::error_code& ec) {
    if (!leftovers.empty()) out.write(leftovers.data(), (std::streamsize)leftovers.size());
    char buf[8192];
    for (;;) {
        std::size_t n = socket.read_some(boost::asio::buffer(buf), ec);
        if (ec == boost::asio::error::eof) return true;
        if (ec) return false;
        out.write(buf, (std::streamsize)n);
    }
}

static bool write_until_close_ssl(ssl::stream<tcp::socket>& stream, std::ofstream& out, std::string leftovers, boost::system::error_code& ec) {
    if (!leftovers.empty()) out.write(leftovers.data(), (std::streamsize)leftovers.size());
    char buf[8192];
    for (;;) {
        std::size_t n = stream.read_some(boost::asio::buffer(buf), ec);
        if (ec == boost::asio::error::eof) return true;
        if (ec) return false;
        out.write(buf, (std::streamsize)n);
    }
}

static DownloadResult do_http(const ParsedUrl& pu, const std::string& url, const std::string& out_dir) {
    DownloadResult dr; dr.url = url;
    boost::asio::io_context ioc;
    tcp::resolver resolver(ioc);
    tcp::socket socket(ioc);
    boost::system::error_code ec;

    auto res = resolver.resolve(pu.host, pu.port, ec);
    if (ec) { dr.error = "resolve: " + ec.message(); return dr; }
    boost::asio::connect(socket, res, ec);
    if (ec) { dr.error = "connect: " + ec.message(); return dr; }

    std::ostringstream req;
    req << "GET " << pu.target << " HTTP/1.1\r\n"
        << "Host: " << pu.host << "\r\n"
        << "Accept: */*\r\n"
        << "Accept-Encoding: identity\r\n"
        << "Connection: close\r\n"
        << "User-Agent: Mozilla/5.0 (Windows NT 10.0; Win64; x64) downloader/1.0\r\n\r\n";
    boost::asio::write(socket, boost::asio::buffer(req.str()), ec);
    if (ec) { dr.error = "write: " + ec.message(); return dr; }

    std::string header_blob, leftovers;
    if (!read_headers(socket, header_blob, leftovers, ec)) {
        dr.error = "read headers: " + ec.message(); return dr;
    }

    int status = 0;
    std::map<std::string,std::string> headers;
    parse_header_lines(header_blob, status, headers);
    dr.status_code = status;
    if (status != 200) return dr; // перехватит выше по стеку

    std::string fname = choose_filename(headers, pu);
    if (fname.empty()) fname = "file";
    fname = utils::sanitize_filename(fname);
    if (!utils::ensure_directory(out_dir)) { dr.error = "cannot create output dir"; return dr; }
    
    std::string full = utils::reserve_unique_path(out_dir, fname);
    if (full.empty()) { dr.error = "cannot reserve output file"; return dr; }

    struct Guard {
        std::string p;
        ~Guard(){ if(!p.empty()) utils::release_reserved_path(p); }
    } guard{full};

    std::ofstream out(full, std::ios::binary);

    if (!out) { dr.error = "cannot open file for write"; return dr; }

    // способ чтения тела
    auto it_te = headers.find("transfer-encoding");
    auto it_cl = headers.find("content-length");
    bool chunked = (it_te != headers.end() && it_te->second.find("chunked") != std::string::npos);

    bool ok = false;
    if (chunked) {
        ok = write_chunked_to_file(socket, out, leftovers, ec);
    } else if (it_cl != headers.end()) {
        std::size_t n = 0;
        try { n = static_cast<std::size_t>(std::stoull(it_cl->second)); }
        catch (...) { /* ignore */ }
        ok = write_length_to_file(socket, out, leftovers, n, ec);
    } else {
        ok = write_until_close(socket, out, leftovers, ec);
    }

    out.close();
    if (!ok) { dr.error = "read body: " + ec.message(); return dr; }
    dr.saved_path = full;
    dr.filename_used = fs::path(full).filename().string();
    return dr;
}

static DownloadResult do_https(const ParsedUrl& pu, const std::string& url, const std::string& out_dir) {
    DownloadResult dr; dr.url = url;
    boost::asio::io_context ioc;
    ssl::context ctx(ssl::context::tls_client);
    // Отключаем проверку сертификата
    ctx.set_verify_mode(ssl::verify_none);

    tcp::resolver resolver(ioc);
    ssl::stream<tcp::socket> stream(ioc, ctx);
    boost::system::error_code ec;

    // SNI: имя хоста для TLS, некоторые серверы без этого отвечают ошибками/503
    if(!SSL_set_tlsext_host_name(stream.native_handle(), pu.host.c_str())) {
        logger::error("Не удалось установить SNI для хоста: " + pu.host);
    }

    auto res = resolver.resolve(pu.host, pu.port, ec);
    if (ec) { dr.error = "resolve: " + ec.message(); return dr; }
    boost::asio::connect(stream.next_layer(), res, ec);
    if (ec) { dr.error = "connect: " + ec.message(); return dr; }

    stream.handshake(ssl::stream_base::client, ec);
    if (ec) { dr.error = "handshake: " + ec.message(); return dr; }

    std::ostringstream req;
    req << "GET " << pu.target << " HTTP/1.1\r\n"
        << "Host: " << pu.host << "\r\n"
        << "Accept: */*\r\n"
        << "Accept-Encoding: identity\r\n"
        << "Connection: close\r\n"
        << "User-Agent: Mozilla/5.0 (Windows NT 10.0; Win64; x64) downloader/1.0\r\n\r\n";
    boost::asio::write(stream, boost::asio::buffer(req.str()), ec);
    if (ec) { dr.error = "write: " + ec.message(); return dr; }

    std::string header_blob, leftovers;
    if (!read_headers_ssl(stream, header_blob, leftovers, ec)) {
        dr.error = "read headers: " + ec.message(); return dr;
    }

    int status = 0;
    std::map<std::string,std::string> headers;
    parse_header_lines(header_blob, status, headers);
    dr.status_code = status;
    if (status != 200) return dr;

    std::string fname = choose_filename(headers, pu);
    if (fname.empty()) fname = "file";
    fname = utils::sanitize_filename(fname);
    if (!utils::ensure_directory(out_dir)) { dr.error = "cannot create output dir"; return dr; }
    
    std::string full = utils::reserve_unique_path(out_dir, fname);
    if (full.empty()) { dr.error = "cannot reserve output file"; return dr; }

    struct Guard {
        std::string p;
        ~Guard(){ if(!p.empty()) utils::release_reserved_path(p); }
    } guard{full};

    std::ofstream out(full, std::ios::binary);

    if (!out) { dr.error = "cannot open file for write"; return dr; }

    auto it_te = headers.find("transfer-encoding");
    auto it_cl = headers.find("content-length");
    bool chunked = (it_te != headers.end() && it_te->second.find("chunked") != std::string::npos);

    bool ok = false;
    if (chunked) {
        ok = write_chunked_to_file_ssl(stream, out, leftovers, ec);
    } else if (it_cl != headers.end()) {
        std::size_t n = 0;
        try { n = static_cast<std::size_t>(std::stoull(it_cl->second)); }
        catch (...) { /* ignore */ }
        ok = write_length_to_file_ssl(stream, out, leftovers, n, ec);
    } else {
        ok = write_until_close_ssl(stream, out, leftovers, ec);
    }

    out.close();
    if (!ok) { dr.error = "read body: " + ec.message(); return dr; }
    dr.saved_path = full;
    dr.filename_used = fs::path(full).filename().string();
    return dr;
}

DownloadResult download_to_file(const std::string& url, const std::string& out_dir) {
    ParsedUrl pu;
    if (!parse_url(url, pu)) {
        return DownloadResult{url, 0, "", "", "bad url"};
    }
    if (pu.scheme == "http") {
        return do_http(pu, url, out_dir);
    } else if (pu.scheme == "https") {
        return do_https(pu, url, out_dir);
    } else {
        return DownloadResult{url, 0, "", "", "unsupported scheme"};
    }
}
