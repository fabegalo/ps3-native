#pragma once
#include <cstdint>
#include <cstdio>
extern "C" int ps3_native_install_validate(const char*);
extern "C" int32_t ps3_native_install_create(const char*, const uint8_t*, char*, char*);
extern "C" int32_t ps3_native_install_permit(const char*, char*, char*);
extern "C" int32_t ps3_native_install_string(int32_t, const char*);
extern "C" int32_t ps3_native_install_open(const char*, uint32_t, uint32_t, FILE**);
extern "C" void ps3_native_install_charge(uint64_t);
extern "C" int32_t ps3_native_fs_existing_mount(const char*,const char*,const char*,const char*);
extern "C" int ps3_native_storage_translate(const char*,char*,size_t,const char*);
extern "C" int32_t ps3_native_storage_disk_free(const char*,uint64_t*,uint64_t*);
extern "C" int32_t ps3_native_storage_geometry(const char*,uint64_t*,uint64_t*,uint64_t*);
extern "C" int32_t ps3_native_storage_free_size(const char*,uint32_t*,uint64_t*);
extern "C" int32_t ps3_native_storage_medium(uint32_t,uint32_t,uint64_t);
extern "C" int32_t ps3_native_storage_device_open(uint64_t,uint64_t);
extern "C" int32_t ps3_native_storage_info(uint64_t,uint64_t);
extern "C" int ps3_native_storage_hdd_mount(const char*,const char*,const char*,int32_t*);
extern "C" int32_t ps3_native_storage_unmount(const char*,int32_t,int32_t);
extern "C" int32_t ps3_native_storage_configuration(uint64_t,uint64_t);
extern "C" int32_t ps3_native_storage_device_list(uint32_t,uint32_t,uint32_t,uint64_t);
extern "C" int32_t ps3_native_storage_mkdir(const char*,uint32_t);
extern "C" int32_t ps3_native_storage_rmdir(const char*);
extern "C" int32_t ps3_native_storage_unlink(const char*);
extern "C" int ps3_native_storage_directory_mode(const char*,uint32_t*);
extern "C" int ps3_native_storage_file_mode(const char*,uint32_t*);
extern "C" int32_t ps3_native_storage_chmod(const char*,uint32_t);
extern "C" int32_t ps3_native_storage_utime(const char*,int64_t accessed,int64_t modified);
extern "C" int32_t ps3_native_storage_truncate(const char*,uint64_t);
extern "C" int32_t ps3_native_storage_rename(const char*,const char*);
extern "C" int32_t ps3_native_storage_truncate_file(FILE*,const char*,uint64_t);
extern "C" int32_t ps3_native_storage_open(const char*,uint32_t,uint32_t,FILE**);
extern "C" int ps3_native_storage_volume_path(const char*);
extern "C" int32_t ps3_native_storage_volume_stat(const char*,uint8_t*);
extern "C" int32_t ps3_native_storage_volume_opendir(const char*,void**);
extern "C" int32_t ps3_native_storage_volume_readdir(void*,uint8_t*,uint64_t*);
extern "C" void ps3_native_storage_volume_closedir(void*);
extern "C" int32_t ps3_native_storage_volume_read(void*,void*,uint32_t,uint32_t*);
extern "C" int32_t ps3_native_storage_volume_write(void*,const void*,uint32_t,uint32_t*);
extern "C" int32_t ps3_native_storage_volume_seek(void*,int64_t,uint32_t,uint64_t*);
extern "C" int32_t ps3_native_storage_volume_fstat(void*,uint8_t*);
extern "C" int32_t ps3_native_storage_volume_sync(void*);
extern "C" void ps3_native_storage_volume_close(void*);

extern "C" int32_t ps3_native_cache_mount(const char*,char*,size_t);
extern "C" int32_t ps3_native_cache_clear();
