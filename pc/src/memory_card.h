#pragma once

typedef enum {
    PC_SAVE_CARD_ABSENT,
    PC_SAVE_CARD_READY,
    PC_SAVE_CARD_UNFORMATTED,
} pc_save_card_status;

typedef struct {
    char name[20];
    int size;
} pc_save_card_file;

int pc_save_card_probe(int slot);
pc_save_card_status pc_save_card_get_status(int slot);
int pc_save_card_format(int slot);
int pc_save_card_list(int slot, pc_save_card_file* files, int capacity);

int pc_save_file_create(const char* path, int blocks);
int pc_save_file_read(const char* path, void* buffer, int bytes);
int pc_save_file_write(const char* path, void* buffer, int bytes);
int pc_save_file_remove(const char* path);
int pc_save_file_rename(const char* from, const char* to);

/* Keep a file open across transfers. A positive block count creates a file. */
int pc_save_file_open(const char* path, int writing, int blocks);
int pc_save_file_transfer(int fd, void* buffer, int bytes, int writing);
int pc_save_file_close(int fd);
