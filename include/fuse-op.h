/*//////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
Copyright European Organization for Nuclear Research (CERN)
Licensed under the Apache License, Version 2.0 (the "License");
You may not use this file except in compliance with the License.
You may obtain a copy of the License at http://www.apache.org/licenses/LICENSE-2.0
Authors:
 - Gabriele Gaetano Fronzé, <gfronze@cern.ch>, 2019-2020
 - Vivek Nigam <viveknigam.nigam3@gmail.com>, 2020
/*//////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

#ifndef RUCIO_FUSE_POSIX_OP_H
#define RUCIO_FUSE_POSIX_OP_H

#include <stdlib.h>
#include <stdio.h>
#include <stddef.h>
#include <stdbool.h>
#include <unistd.h>
#include <REST-API.h>
#include <utils.h>
#include <string.h>
#include <iostream>
#include <fastlog.h>
#include <algorithm>

#include <pwd.h>

#include "constants.h"
#include "globals.h"
#include "download-cache.h"
#include "rucio-download.h"
#include "download-pipeline.h"
#include <errno.h>

#include <gfal-download.h>

using namespace fastlog;

////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// This is the method which renders the posix namespace and set the file/dir permissions
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
static int rucio_getattr (const char *path, struct stat *st){
  if (is_hidden(path))
  {
    fastlog(DEBUG, "returning from rucio_getattr");
    return 0;
  }

  if (is_mac_specific(path))
  {
    fastlog(DEBUG, "returning from rucio_getattr");
    return 0;
  }

  fastlog(DEBUG,"Handling this path: %s in rucio_getattr", path);
  struct fuse_context *ctx = fuse_get_context();
  uid_t uid = ctx->uid;
  pid_t calling_pid = ctx->pid;
  std::string username = getpwuid(uid)->pw_name;
  std::cout << "call from " << username << " " << calling_pid << " in rucio_getattr" << std::endl; // TODO: Remove
  if ( !is_root_path(path) ) {
    fastlog(INFO, "line zero");
    auto authenticationResult = authenticate_user(path, uid, calling_pid, username);
    if (authenticationResult != TOKEN_OK)
    {
      fastlog(INFO, "access denied to %s", username.c_str());
      fastlog(DEBUG, "returning from rucio_getattr");
      return -EACCES;
    }
  }
  st->st_uid = getuid();
	st->st_gid = getgid();
	st->st_atime = time( nullptr );
	st->st_mtime = time( nullptr );

	// If it is the root path list the connected servers
	if ( is_root_path(path) ) {
	  st->st_mode = S_IFDIR | 0755;
		st->st_nlink = 2 + rucio_list_servers().size();

  // If it is a server mountpoint render the inner scopes
	} else if (is_server_mountpoint(path)) {
    std::string server_short_name = extract_server_name(path);

    if(not server_exists(server_short_name)){
      fastlog(ERROR, "Server %s doesn't exist.", server_short_name.data());
      fastlog(DEBUG, "returning from rucio_getattr");
      return -ENOENT;
    }

    auto scopes = rucio_list_scopes(server_short_name, uid, calling_pid, username);
    st->st_mode = S_IFDIR | 0755;
    st->st_nlink = 2 + scopes.size();

  // If is one of the top level scopes list the dids inside
  } else if (is_main_scope(path)) {
    std::string server_short_name = extract_server_name(path);
    std::string scope = extract_scope(path);

    if(not scope_exists(server_short_name, scope, uid, calling_pid, username)){ 
      fastlog(ERROR, "Scope %s at server %s doesn't exist.", scope.data(), server_short_name.data());
      fastlog(DEBUG, "returning from rucio_getattr");
      return -ENOENT;
    }

    auto dids = rucio_list_dids(scope, server_short_name, uid, calling_pid, username);
    st->st_mode = S_IFDIR | 0755;
    st->st_nlink = 2 + dids.size();

  // Otherwise, if a container (or a dataset), list its dids
  } else if (rucio_is_container(path, uid, calling_pid, username)) {
    std::string server_short_name = extract_server_name(path);
    auto container_dids = rucio_list_container_dids(extract_scope(path), extract_name(path), server_short_name, uid, calling_pid, username);
    auto nFiles = std::count_if(container_dids.begin(),container_dids.end(),[](const rucio_did& did){ return did.type == rucio_data_type::rucio_file; });
    st->st_mode = S_IFDIR | 0755;
    st->st_nlink = 2 + container_dids.size() - nFiles;

  // If it's a file just create the inode
  } else {
    st->st_mode = S_IFREG | 0644;
    st->st_nlink = 1;
    st->st_size = rucio_get_size(path, uid, calling_pid, username);
  }
  fastlog(DEBUG, "returning from rucio_getattr");
	return 0;
}

static int finalize_filler(void *buffer, fuse_fill_dir_t filler){
  filler(buffer, ".", nullptr, 0 );
  filler(buffer, "..", nullptr, 0 );
  return 0;
}

////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// This is the method called when using cd
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
static int rucio_readdir(const char *path, void *buffer, fuse_fill_dir_t filler, off_t offset, struct fuse_file_info *fi)
{
  struct fuse_context *ctx = fuse_get_context();
  uid_t uid = ctx->uid;
  pid_t calling_pid = ctx->pid;
  std::string username = getpwuid(uid)->pw_name;
  std::cout << "call from " << username << " " << calling_pid << " in rucio_readdir" << std::endl; // TODO: Remove
  fastlog(DEBUG,"Handling this path: %s in rucio_readdir", path);
  if ( !is_root_path(path) ) {
    auto authenticationResult = authenticate_user(path, uid, calling_pid, username);
    if (authenticationResult != TOKEN_OK)
    {
      fastlog(INFO, "access denied to %s", username);
      fastlog(DEBUG, "returning from rucio_readdir");
      return -EACCES;
    }
  }

  if (is_hidden(path)) 
  {
    fastlog(DEBUG, "returning from rucio_readdir");
    return 0;
  }

  // At root path just render all the servers
  if (is_root_path(path))	{
    auto servers = rucio_list_servers();

    for(auto const& server : servers){
      filler(buffer, server.data(), nullptr, 0 );
    }
    fastlog(DEBUG, "returning from rucio_readdir");
    return finalize_filler(buffer, filler);

	}	else {
	  std::string server_short_name = extract_server_name(path);

	  // At server mountpoint render all the scopes
	  if (is_server_mountpoint(path)) {
	    auto scopes = rucio_list_scopes(server_short_name, uid, calling_pid, username);

      for(auto const& scope : scopes){
        filler(buffer, scope.data(), nullptr, 0 );
      }
      fastlog(DEBUG, "returning from rucio_readdir");
      return finalize_filler(buffer, filler);

	  } else {
      // If is one of the top level scopes list the dids inside
      if (is_main_scope(path)) {
        auto dids = rucio_list_dids(extract_scope(path), server_short_name, uid, calling_pid, username);

        for(auto const& did : dids){
          filler(buffer, did.name.data(), nullptr, 0 );
        }
        fastlog(DEBUG, "returning from rucio_readdir");
        return finalize_filler(buffer, filler);

      // Otherwise, if a container (or a dataset), list its dids
      } else if (rucio_is_container(path, uid, calling_pid, username)) {
        auto container_dids = rucio_list_container_dids(extract_scope(path), extract_name(path), server_short_name, uid, calling_pid, username);

        auto nFiles = std::count_if(container_dids.begin(),container_dids.end(),[](const rucio_did& did){ return did.type == rucio_data_type::rucio_file; });
        
        //TODO: Handle dids taking care of loops!
        for(auto const& did : container_dids){
          filler(buffer, did.name.data(), nullptr, 0 );
        }
        fastlog(DEBUG, "returning from rucio_readdir");
        return finalize_filler(buffer, filler);
      }
    }
	}
  fastlog(DEBUG, "returning from rucio_readdir");
  return 0;
}

std::mutex downloadmutex;

int rucio_read_sync(const char *path, char *buffer, size_t size, off_t offset, struct fuse_file_info *fi)
{
 fastlog(DEBUG,"Handling this path: %s in rucio_read", path);
  struct fuse_context *ctx = fuse_get_context();
  uid_t uid = ctx->uid;
  pid_t calling_pid = ctx->pid;
  std::string username = getpwuid(uid)->pw_name;
  std::cout << "call from " << username  << "(" << uid << ")"  << calling_pid <<" in rucio_read" << std::endl; // TODO: Remove
  if ( !is_root_path(path) ) 
  {
    auto authenticationResult = authenticate_user(path, uid, calling_pid, username);
    if (authenticationResult != TOKEN_OK)
    {
      fastlog(DEBUG, "returning from rucio_read");
      return -EACCES;
    }
    // TODO: Remove this block, it is just for testing
    auto davspath = rucio_get_replicas_metalinks(path, uid, calling_pid, username);
    fastlog(DEBUG, "davspath is %s", davspath[0].data());
  }

  fastlog(INFO, "line five"); // TODO: Remove
  
  // If path is not a directory hendle the file
  if(not is_server_mountpoint(path) and not is_main_scope(path) and not rucio_is_container(path, uid, calling_pid, username)){
    std::scoped_lock lock(downloadmutex);
    auto server_name = extract_server_name(path);
    auto did = get_did(path);
    std::string cache_root = rucio_cache_path + "/" + server_name + "/" + extract_scope(path);
    std::string cache_path = cache_root + "/" + extract_name(path);

    // Check if file has been downloaded already and cached
    if(not rucio_download_cache.is_cached(cache_path)) {
      auto ctx = fuse_get_context();
      // Check if file has previously been downlaoded
      if (std::filesystem::exists(cache_path)) {
        FILE* file = std::fopen(cache_path.c_str(), "rb");
        rucio_download_cache.add_file(cache_path, file);
      } // If file is downloading avoid enqueue-ing it again
      else {
        //  make sure the user authentication did not timeout during wait
        auto authenticationResult = authenticate_user(path, uid, calling_pid, username);
        if (authenticationResult != TOKEN_OK)
        {
          fastlog(DEBUG, "returning from rucio_read");
          return -EACCES;
        }
        rucio_download_info* download_info = new rucio_download_info(did, path, uid, calling_pid, username);
        download_info = rucio_download_wrapper(*download_info);
        // Notify the file is not there (yet)
        if (download_info->fdownloaded) {
          FILE* file = std::fopen(cache_path.c_str(), "rb");
          rucio_download_cache.add_file(cache_path, file);
        }
        else
        {
          fastlog(ERROR, "download failed for file %s", did.c_str());
          fastlog(DEBUG, "returning from rucio_read");
          return -EIO;
        }
      }
    }
    // Getting the file from cache and retrieving its size
    FILE* file = rucio_download_cache.get_file(cache_path);
    off_t file_size = rucio_get_size(path, uid, calling_pid, username);
    fastlog(DEBUG, "filesize is %ld and offset is %ld", file_size, offset);

    fastlog(INFO, "line nine"); // TODO: Remove
    // Avoid going over end of file
    if (offset > file_size)
    {
      fastlog(DEBUG, "returning from rucio_read");
      return 0;
    }

    fastlog(INFO, "line ten"); // TODO: Remove
    // Apply offset to file and fread into buffer the requested number of bytes
    fseeko(file, offset, SEEK_SET);
    fread(buffer, sizeof(char), size, file);
    fastlog(DEBUG, "returning from rucio_read");
    return std::min(size , (size_t)(file_size - offset));
  }
  fastlog(DEBUG, "returning from rucio_read");
  return -1;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// This method is called when a file entity is opened
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
static int rucio_read(const char *path, char *buffer, size_t size, off_t offset, struct fuse_file_info *fi)
{
  fastlog(DEBUG,"Handling this path: %s in rucio_read", path);
  struct fuse_context *ctx = fuse_get_context();
  uid_t uid = ctx->uid;
  pid_t calling_pid = ctx->pid;
  std::string username = getpwuid(uid)->pw_name;
  if ( !is_root_path(path) ) {
    auto authenticationResult = authenticate_user(path, uid, calling_pid, username);
    if (authenticationResult != TOKEN_OK)
    {
      fastlog(DEBUG, "returning from rucio_read");
      return -EACCES;
    }
  }

  
  // If path is not a directory hendle the file
  if(not is_server_mountpoint(path) and not is_main_scope(path) and not rucio_is_container(path, uid, calling_pid, username))
  {
    auto server_name = extract_server_name(path);
    auto did = get_did(path);
    std::string cache_root = rucio_cache_path + "/" + server_name + "/" + extract_scope(path);
    std::string cache_path = cache_root + "/" + extract_name(path);

    // Check if file has been downloaded already and cached
    if(not rucio_download_cache.is_cached(cache_path)) {
      auto ctx = fuse_get_context();
      // Check if file has previously been downlaoded
      if (std::filesystem::exists(cache_path)) {
        FILE* file = std::fopen(cache_path.c_str(), "rb");
        rucio_download_cache.add_file(cache_path, file);
      } // If file is downloading avoid enqueue-ing it again
      else if(is_downloading(path))
      {
        while (rucio_download_pipeline.downloaded.size() > 0)
        {
          auto downloaded = rucio_download_pipeline.downloaded.pinch();
          set_downloaded(downloaded.fpath);
          FILE* file = std::fopen(downloaded.full_cache_path().c_str(), "rb");
          rucio_download_cache.add_file(downloaded.full_cache_path(), file);
        }
        if (is_downloading(path))
        {
          fastlog(DEBUG, "returning from rucio_read");
          return -EINPROGRESS;
        }
      // Otherwise download it
      } else {
        //printToPID(ctx->pid, "\nFile "+did+" @ "+server_name+" is not cached. Download started...\n");
        // If not downloaded yet, download file appending its infos to the download jobs queue
        rucio_download_pipeline.append_new_download(rucio_download_info(did, path, uid, calling_pid, username));
        set_downloading(path);
        // Notify the file is not there (yet)
        fastlog(DEBUG, "returning from rucio_read");
        return -EAGAIN;
      }
    }
    // Getting the file from cache and retrieving its size
    FILE* file = rucio_download_cache.get_file(cache_path);
    off_t file_size = rucio_get_size(path, uid, calling_pid, username);

    // Avoid going over end of file
    if (offset > file_size)
    {
      fastlog(DEBUG, "returning from rucio_read");
      return 0;
    }

    // Apply offset to file and fread into buffer the requested number of bytes
    fseeko(file, offset, SEEK_SET);
    fread(buffer, sizeof(char), size, file);
    fastlog(DEBUG, "returning from rucio_read");
    return std::min(size , (size_t)(file_size - offset));
  }
  fastlog(DEBUG, "returning from rucio_read");
  return -1;
}

static int rucio_release(const char *path, struct fuse_file_info *fi)
{
  fastlog(INFO, "Releasing file %s", path);
  auto server_name = extract_server_name(path);
  std::string cache_root = rucio_cache_path + "/" + server_name + "/" + extract_scope(path);
  std::string cache_path = cache_root + "/" + extract_name(path);
  rucio_download_cache.cache.erase(cache_path);
  return 0;
}

std::map<std::string, std::pair<std::mutex*, std::pair<gfal_connection, off_t>>> open_connections;
std::mutex stream_setup_mutex;


static int streaming_release(const char *path, struct fuse_file_info *fi)
{
  try
  {
    fastlog(INFO, "Releasing connection to %s", path);
    std::scoped_lock lock(stream_setup_mutex);
    if (open_connections.find(path) != open_connections.end())
    {
      std::mutex* mtx = open_connections[path].first;
      {
        std::scoped_lock lock2(*mtx);
        gfal_connection connection = open_connections[path].second.first;
      
        if (!close_connection(connection))
        {
          fastlog(ERROR, "Failed to close connection for %s", path);
        }
        open_connections.erase(path);
      }
      delete mtx;
    }
  }
  catch(const std::exception& e)
  {
    fastlog(ERROR, "Exception during connection cleanup for %s: %s", path, e.what());
    return -EIO;
  }
  
  fastlog(DEBUG, "returning from stream_release");
  return 0;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// This method is called when a file entity is opened
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
static int streaming_read(const char *path, char *buffer, size_t size, off_t offset, struct fuse_file_info *fi)
{
  fastlog(DEBUG,"Handling this path: %s in streaming_read", path);
  struct fuse_context *ctx = fuse_get_context();
  uid_t uid = ctx->uid;
  pid_t calling_pid = ctx->pid;
  std::string username = getpwuid(uid)->pw_name;
  if ( !is_root_path(path) ) {
    auto authenticationResult = authenticate_user(path, uid, calling_pid, username);
    if (authenticationResult != TOKEN_OK)
    {
      fastlog(DEBUG, "returning from streaming_read");
      return -EACCES;
    }
  }

  // If path is not a directory hendle the file
  if(not is_server_mountpoint(path) and not is_main_scope(path) and not rucio_is_container(path, uid, calling_pid, username))
  {
    fastlog(DEBUG, "locking stream_setup_mutex 1"); // TODO: Remove
    stream_setup_mutex.lock();
    gfal_connection connection;
    off_t current_offset;
    std::mutex* mtx;
    try
    {
      if (open_connections.find(path) == open_connections.end())
      {
        auto davspaths = rucio_get_replicas_metalinks(path, uid, calling_pid, username);
        auto davspath = davspaths[0];
        fastlog(INFO, "downloading from %s", davspaths[0].data());
        
        if (!open_connection(connection, davspath.c_str(),
                             get_server_token(extract_server_name(path), uid).conn_token.c_str()))
        {
          fastlog(ERROR, "Failed to open connection for %s", path);
          fastlog(DEBUG, "unlocking stream_setup_mutex 1.1"); // TODO: Remove
          stream_setup_mutex.unlock();
          return -EIO;
        }
        open_connections.emplace(path, std::make_pair(new std::mutex(), std::make_pair(connection, 0)));
      }
      fastlog(DEBUG, "locking file mutex 1"); // TODO: Remove
      mtx = open_connections[path].first;
      mtx->lock();
      connection = open_connections[path].second.first;
      current_offset = open_connections[path].second.second;
      open_connections[path].second.second = offset + size;
      fastlog(DEBUG, "unlocking stream_setup_mutex 1.3"); // TODO: Remove
      stream_setup_mutex.unlock();
    }
    catch (const std::exception& e)
    {
      fastlog(DEBUG, "unlocking stream_setup_mutex 1.2"); // TODO: Remove
      stream_setup_mutex.unlock();
      fastlog(ERROR, "Exception during connection setup for %s: %s", path, e.what());
      streaming_release(path, fi);
      return -EIO;
    }
    
    try
    {
      /* code */
      off_t file_size = rucio_get_size(path, uid, calling_pid, username);

      // Avoid going over end of file
      if (offset > file_size)
      {
        fastlog(DEBUG, "past end of file, returning from streaming_read");
        return 0;
      }

      fastlog(DEBUG, "file_size is %ld, reading %ld at offset %ld", file_size,  size, offset);
      int result;
      if (current_offset == offset)
      {
        result = download(connection, -1, std::min(size , (size_t)(file_size - offset)), buffer);
      }
      else
      {
        result = download(connection, offset, std::min(size , (size_t)(file_size - offset)), buffer);
      }
      if (result != EXIT_SUCCESS)
      {
        fastlog(ERROR, "Download failed for %s", path);
        fastlog(DEBUG, "unlocking file mutex 1.1"); // TODO: Remove
        mtx->unlock();
        streaming_release(path, fi);
        return -EIO;
      }
      fastlog(DEBUG, "unlocking file mutex 1.3"); // TODO: Remove
      mtx->unlock();
      fastlog(DEBUG, "returning from streaming_read");
      return std::min(size , (size_t)(file_size - offset));
    }
    catch(const std::exception& e)
    {
      fastlog(DEBUG, "unlocking file mutex 1.2"); // TODO: Remove
      mtx->unlock();
      fastlog(ERROR, "Exception during reading of for %s: %s", path, e.what());
      streaming_release(path, fi);
      return -EIO;
    }
  }
}


#endif //RUCIO_FUSE_POSIX_OP_H
