#ifndef UTILS_H
#define UTILS_H

#include <string>
#include <vector>
#include <optional>

namespace utils {
    std::vector<std::string> readUrls(const std::string& filename);

    // Создаёт директорию и все недостающие родительские (если нет)
    bool ensure_directory(const std::string& dir);

    // Возвращает корректное имя файла (заменяет запрещённые символы на '_')
    std::string sanitize_filename(const std::string& name);

    // Проверка существования файла по полному пути
    bool file_exists(const std::string& fullpath);

    // Возвращает уникальный путь: если файл существует, добавляет (1), (2), ...
    std::string unique_path(const std::string& dir, const std::string& filename);

    // Получить имя файла из URL-пути (последний сегмент)
    std::string filename_from_url_path(const std::string& path);

    // Парсинг filename из заголовка Content-Disposition (attachment)
    std::optional<std::string> filename_from_content_disposition(const std::string& cd);

    // Если не удалось — вернёт пустую строку
    std::string reserve_unique_path(const std::string& dir, const std::string& filename);

    // Снять бронь имени
    void release_reserved_path(const std::string& fullpath);
}

#endif
