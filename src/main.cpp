#include "logger.h"
#include "utils.h"
#include "downloader.h"
#include <iostream>
#include <string>

int main(int argc, char* argv[]) {
    if (argc != 4) {
        logger::error("Неверное количество аргументов.");
        std::cerr << "Использование: " << argv[0] 
                  << " <file_with_urls> <output_dir> <threads>\n";
        return 1;
    }

    std::string urlFile = argv[1];
    std::string outputDir = argv[2];
    int threads = 0;
    try {
        threads = std::stoi(argv[3]);
    } catch (...) {
        logger::error("Неверный формат числа потоков.");
        return 1;
    }

    if (threads < 1 || threads > 999) {
        logger::error("Количество потоков должно быть в диапазоне [1..999].");
        return 1;
    }

    logger::info("Запуск программы.");
    logger::info("Файл со списком URL: " + urlFile);
    logger::info("Выходная директория: " + outputDir);
    logger::info("Количество потоков: " + std::to_string(threads));

    auto urls = utils::readUrls(urlFile);
    if (urls.empty()) {
        logger::error("Список URL пуст. Нечего загружать.");
        logger::info("Завершение программы.");
        return 1;
    }

    run_downloads(urls, outputDir, threads);

    logger::info("Завершение программы.");
    return 0;
}
