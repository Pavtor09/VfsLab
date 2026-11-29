#ifndef _VTFS_STORAGE_H
#define _VTFS_STORAGE_H
#define VTFS_NAME_MAX 256

#include "linux/types.h"


struct vtfs_treenod;
struct vtfs_store;
struct vtfs_inode;


int vtfs_storage_create_root(ino_t *out_root_ino);

int vtfs_ram_create(ino_t parent, const char* name, umode_t mode,ino_t* out_ino);
void vtfs_storage_destroy_tree(struct vtfs_treenod* root);

ino_t vtfs_get_ino(const struct vtfs_treenod* node);

umode_t vtfs_node_get_mode(const struct vtfs_treenod *node);

int vtfs_storage_lookup(ino_t parent, const char *name, ino_t *out_ino, umode_t *out_mode);
struct vtfs_treenod* vtfs_storage_create(struct vtfs_treenod* parent, const char* name, umode_t mode);
int vtfs_storage_rmdir(ino_t parent, char name[VTFS_NAME_MAX]);

int vtfs_storage_unlink(ino_t parent, char name[VTFS_NAME_MAX]);
int vtfs_storage_child_at(ino_t dir, loff_t pos, char name[VTFS_NAME_MAX], ino_t *out_ino, umode_t *out_mode);

void vtfs_storage_destroy(void);

#endif
