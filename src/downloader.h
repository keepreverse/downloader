#ifndef DOWNLOADER_H
#define DOWNLOADER_H

#include <string>
#include <vector>

void run_downloads(const std::vector<std::string>& urls,
                   const std::string& out_dir,
                   int concurrency);

#endif
