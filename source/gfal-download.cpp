#include "gfal-download.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>

#include <algorithm>
#include <iostream>

#include <fastlog.h>
using namespace fastlog;

void report_error(const char* message, GError*& error)
{
    if (error) {
        fastlog(ERROR, "%s: (%d) %s\n", message, error->code, error->message);
        g_error_free(error);
        error = nullptr;
    } else {
        fastlog(ERROR, "%s\n", message);
    }
}

bool close_connection(gfal_connection& connection)
{
    bool success = true;
    if (connection.context && connection.fd >= 0) {
        GError* error = nullptr;
        if (gfal2_close(connection.context, connection.fd, &error) != 0) {
            report_error("Could not close GFAL2 file", error);
            success = false;
        }
    }
    if (connection.context) {
        gfal2_context_free(connection.context);
    }
    connection = {};
    return success;
}

bool open_connection(gfal_connection& connection, const char* url, const char* token)
{
    GError* error = nullptr;
    connection.context = gfal2_context_new(&error);
    if (!connection.context || error) {
        report_error("Could not create GFAL2 context", error);
        return false;
    }

    gfal2_cred_t* bearer_credential = gfal2_cred_new(GFAL_CRED_BEARER, token);
    if (!bearer_credential) {
        fastlog(ERROR, "Could not create bearer credential\n");
        gfal2_context_free(connection.context);
        connection.context = nullptr;
        return false;
    }
    if (gfal2_cred_set(connection.context, url, bearer_credential, &error) != 0) {
        report_error("Could not set OIDC bearer token", error);
        gfal2_cred_free(bearer_credential);
        gfal2_context_free(connection.context);
        connection.context = nullptr;
        return false;
    }
    gfal2_cred_free(bearer_credential);

    connection.fd = gfal2_open(connection.context, url, O_RDONLY, &error);
    if (connection.fd < 0 || error) {
        report_error("Could not open file", error);
        if (connection.fd >= 0) {
            gfal2_close(connection.context, connection.fd, nullptr);
            connection.fd = -1;
        }
        gfal2_context_free(connection.context);
        connection.context = nullptr;
        return false;
    }

    return true;
}

int download(gfal_connection& connection, int offset, std::size_t size, char* buffer)
{
    GError* error = nullptr;
    off_t new_pos = gfal2_lseek(connection.context, connection.fd, offset, SEEK_SET, &error);
    if (new_pos == static_cast<off_t>(-1) || error) {
        report_error("Could not seek in file", error);
        return EXIT_FAILURE;
    }

    ssize_t bytes_read = gfal2_read(connection.context, connection.fd, buffer, size, &error);
    if (bytes_read < 0 || error) {
        report_error("Could not read file", error);
        return EXIT_FAILURE;
    }

    fastlog(DEBUG, "Lyckades läsa %zd bytes från position %d utan att ladda ner hela filen!", bytes_read, offset);
    fastlog(DEBUG, "Value: %.*s", static_cast<int>(std::min<ssize_t>(bytes_read, 80)),
           static_cast<const char*>(buffer));
    std::cout << "Value: ";
    for (ssize_t i = 0; i < std::min<ssize_t>(bytes_read, 20); ++i) {
        std::cout << static_cast<int>(static_cast<unsigned char>(
                         static_cast<const char*>(buffer)[i]))
                  << " ";
    }
    std::cout << std::endl;

    return EXIT_SUCCESS;
}
