/* Devices: which class files a board gets, and what its table says. Host
 * only. A device is a folder with a device.txt; see README.md. */
#ifndef MST_DEVICE_H
#define MST_DEVICE_H

#include "../src/table.h"

typedef struct { char *name, *value; } Setting;
typedef struct { char **items; size_t n; } Strings;

typedef struct {
    char *folder;      /* NULL if only text files were read */
    char *name, *chip; /* chip: NULL if it is not said */
    Setting *settings; /* for the table */
    size_t nsettings;
    Strings sources;   /* folders and class files; the first is the folder itself */
    Strings texts;     /* the files that say all this */
    char error[400];
} Device;

#define DEVICE_FILE "device.txt"
#define DEVICE_NAME_MAX 40

bool is_folder(const char *path);
bool is_device(const char *folder); /* it has a device.txt */
Strings find_devices(const char *project); /* the folders in it that are devices */
/* The class files in a folder, sorted, or the file itself. Those that are in
 * the list already are left out, and so is a file with the name `skip`. */
void list_sources(Strings *l, const char *path, const char *skip);
void add_string_to(Strings *l, const char *s);
void free_strings(Strings *l);

/* Start with a Device of zeros. All return false on error, with a message in d->error. */
bool device_read(Device *d, const char *folder);
bool device_read_text(Device *d, const char *path); /* what it says replaces what is there */
bool device_table(Device *d, uint32_t table[BOARD_MAX / 4], size_t *size);
void device_free(Device *d);

#endif
