#ifndef GFAL_DOWNLOAD_H
#define GFAL_DOWNLOAD_H

#include <gfal_api.h>

#include <cstddef>
#include <vector>

struct gfal_connection {
    gfal2_context_t context = nullptr;
    int fd = -1;
};



int download(gfal_connection& connection, off_t offset, std::size_t size, char* buffer);
bool close_connection(gfal_connection& connection);
bool open_connection(gfal_connection& connection, const char* url, const char* token);

#endif
