#include <linux/slab.h>
#include <linux/list.h>
#include <linux/string.h>
#include <linux/errno.h>
#include "asm-generic/errno-base.h"
#include "asm-generic/errno.h"
#include "linux/gfp_types.h"
#include "linux/llist.h"
#include "linux/rculist.h"
#include "linux/stat.h"
#include "linux/types.h"
#include "linux/xarray.h"
#include "storage.h"


//имена файлов и связь с данными
struct vtfs_treenod{
    char name[VTFS_NAME_MAX];
    ino_t ino;
    struct list_head sibling;
};

//айнод с данными
struct vtfs_inode{
    ino_t ino;
    umode_t mode;
    char* data;
    size_t size;
    size_t capacity;
    unsigned int links;
    struct list_head children;
};

//связь имён с айнодами
struct vtfs_storage{
    struct xarray inodes;
    ino_t root_ino;
    ino_t next_ino;
};

static struct vtfs_storage vtfs_store = {.next_ino = 1000};


int vtfs_storage_create_root(ino_t* out_root_ino){
    if (vtfs_store.root_ino){
        *out_root_ino = vtfs_store.root_ino;
        return 0;
    }
    struct vtfs_inode* root;
    xa_init(&vtfs_store.inodes);
    root = kzalloc(sizeof(*root), GFP_KERNEL);
    if (!root){
        return -ENOMEM;
    }
    root->ino = vtfs_store.next_ino++;
    root->mode = S_IFDIR | 0777;
    root->links = 2;
    INIT_LIST_HEAD(&root->children);
    int err = 0;
    err = xa_insert(&vtfs_store.inodes, root->ino,root,GFP_KERNEL);
    if (err){
        kfree(root);
        return err;
    }
    *out_root_ino = root->ino;
    vtfs_store.root_ino = root->ino;
    return 0;
};

//создание файла или директории
int vtfs_storage_create(ino_t parent, const char* name, umode_t mode, ino_t* out_ino){
    struct vtfs_inode *parent_inode, *inode;
    struct vtfs_treenod *node;
    int err;

    parent_inode = xa_load(&vtfs_store.inodes, parent);
    if (!parent_inode){
        return -ENOENT; // родителя не существует (файл не найден)

    }
    if (!S_ISDIR(parent_inode->mode)){
        return -ENOTDIR; // родитель не директория
    }
    struct vtfs_treenod* tmp;
    list_for_each_entry(tmp, &parent_inode->children,sibling){
        if (!strcmp(tmp->name, name))
        {
            return -EEXIST;
        }
    }

    inode = kzalloc(sizeof(*inode), GFP_KERNEL);
    if (!inode)
        return -ENOMEM; // out of memory

    inode->ino = vtfs_store.next_ino++;
    inode->mode = mode;
    inode->links = 1;
    INIT_LIST_HEAD(&inode->children);

    err = xa_insert(&vtfs_store.inodes, inode->ino, inode, GFP_KERNEL);
    if (err) {
        kfree(inode);
        return err;
    }

    node = kzalloc(sizeof(*node), GFP_KERNEL);
    if (!node) {
        xa_erase(&vtfs_store.inodes, inode->ino);
        kfree(inode);
        return -ENOMEM;
    }

    strscpy(node->name, name, sizeof(node->name));
    node->ino = inode->ino;
    INIT_LIST_HEAD(&node->sibling);
    list_add_tail(&node->sibling, &parent_inode->children);

    *out_ino = inode->ino;
    return 0;

};

//ищет файл по имени и выставляет ino и mode
int vtfs_storage_lookup(ino_t parent, const char *name, ino_t *out_ino, umode_t *out_mode){
    struct vtfs_inode *parent_inode, *inode;
    parent_inode = xa_load(&vtfs_store.inodes, parent);
    if (!parent_inode){
        return -ENOENT; // родителя не существует (файл не найден)

    }
    if (!S_ISDIR(parent_inode->mode)){
        return -ENOTDIR; // родитель не директория
    }
    struct vtfs_treenod* tmp;
    list_for_each_entry(tmp,&parent_inode->children, sibling){
        if (!strcmp(name,tmp->name)){
            inode = xa_load(&vtfs_store.inodes, tmp->ino);
            if (!inode){
                return -ENOENT;
            }
            *out_ino = inode->ino;
            *out_mode = inode->mode;
            return 0;
        }

    }
    return -ENOENT;
};

//выдаёт child по сдвигу
int vtfs_storage_child_at(ino_t dir, loff_t pos, char name[VTFS_NAME_MAX], ino_t *out_ino, umode_t *out_mode){
    loff_t i = 0;
    struct vtfs_inode *parent, *inode;
    struct vtfs_treenod *tmp;
    parent = xa_load(&vtfs_store.inodes, dir);
    if(!parent){
        return -ENOENT;
    }
    if (!S_ISDIR(parent->mode)){
        return -ENOTDIR;
    }

    list_for_each_entry(tmp,&parent->children , sibling){
        if (i == pos){
            strscpy(name,tmp->name,VTFS_NAME_MAX);
            *out_ino = tmp->ino;
            inode = xa_load(&vtfs_store.inodes, tmp->ino);
            if (!inode){
                return -ENOENT;
            }
            *out_mode = inode->mode;
            return 0;
        }
        i++;
    }
    return -ENOENT;
};

//удаление файла
int vtfs_storage_unlink(ino_t parent, char name[VTFS_NAME_MAX]){
    struct vtfs_inode* inode, *deletable;
    inode = xa_load(&vtfs_store.inodes,parent);

    if (!inode){
        return -ENOENT;
    }
    if (!S_ISDIR(inode->mode)){
        return -ENOTDIR;
    }
    struct vtfs_treenod* tmp;
    list_for_each_entry(tmp,&inode->children,sibling){
        if (!strcmp(name,tmp->name)){
            deletable = xa_load(&vtfs_store.inodes,tmp->ino);
            if (!deletable){
                return -ENOENT;
            }
            if (S_ISDIR(deletable->mode)){
                return -EISDIR;
            }

            deletable->links--;
            if( deletable->links <= 0){
                xa_erase(&vtfs_store.inodes,deletable->ino);
                kfree(deletable->data);
                kfree(deletable);
            }
            list_del(&tmp->sibling);
            kfree(tmp);
            return 0;
        }
    }




    return -ENOENT;
};


//удаление директории
int vtfs_storage_rmdir(ino_t parent, char name[VTFS_NAME_MAX]){
    struct vtfs_inode* parent_inode, *deletable;
    struct vtfs_treenod* tmp;
    parent_inode = xa_load(&vtfs_store.inodes,parent);
    if (!parent_inode){
        return -ENOENT;
    }
    if (!S_ISDIR(parent_inode->mode)){
        return -ENOTDIR;
    }
    list_for_each_entry(tmp,&parent_inode->children,sibling ){
        if (!strcmp(name,tmp->name)){
            deletable = xa_load(&vtfs_store.inodes,tmp->ino);
            if (!deletable){
                return -ENOENT;
            }
            if (!list_empty(&deletable->children)){
                return -ENOTEMPTY;
            }
            if (!S_ISDIR(deletable->mode)){
                return -ENOTDIR;
            }
            xa_erase(&vtfs_store.inodes,deletable->ino);
            list_del(&tmp->sibling);
            kfree(tmp);
            kfree(deletable->data);
            kfree(deletable);
            return 0;
        }
    }



return -ENOENT;
}

//удаление всего
void vtfs_storage_destroy(void){
    struct vtfs_inode *inode;
    ino_t index;

    xa_for_each(&vtfs_store.inodes, index, inode){
        struct vtfs_treenod *tmp, *next;

        list_for_each_entry_safe(tmp, next, &inode->children, sibling) {
            list_del(&tmp->sibling);
            kfree(tmp);
        }

        kfree(inode->data);
        kfree(inode);
    }

    xa_destroy(&vtfs_store.inodes);

    vtfs_store.root_ino = 0;
    vtfs_store.next_ino = 1000;
}

//чтение
ssize_t vtfs_storage_read(ino_t ino, loff_t pos, char* buff, size_t len){
    struct vtfs_inode* inode;
    if (pos < 0){
        return -EINVAL;
    }
    inode = xa_load(&vtfs_store.inodes,ino);
    if (!inode){
        return -ENOENT;
    }
    if (S_ISDIR(inode->mode)){
        return -EISDIR;
    }
    if (pos >= inode->size || len == 0|| inode-> size == 0){
        return 0;
    }
    size_t available = inode->size - pos;
    size_t n = (len > available) ? available : len;
    memcpy(buff, inode->data + (size_t)pos, n);
    return n;
}

//запись
ssize_t vtfs_storage_write(ino_t ino, loff_t pos, const char* buff, size_t len){
    struct vtfs_inode* inode;
    inode = xa_load(&vtfs_store.inodes, ino);
    if(!inode){
        return -ENOENT;
    }
    if(S_ISDIR(inode->mode)){
        return -EISDIR;
    }
    if(pos < 0){
        return -EINVAL;
    }
    if (len == 0){
        return 0;
    }
    if (len+pos > inode->capacity){
        size_t new_capacity = (inode->capacity*2 > len+pos) ? inode->capacity*2 : len+pos + (inode->capacity > 0 ? inode->capacity : len);
        char* tmp = krealloc(inode->data,new_capacity,GFP_KERNEL);
        if (!tmp){
           return -ENOMEM;
        }
        inode->data = tmp;
        inode->capacity = new_capacity;
    }
    if (pos > inode->size){
        //дыру занулить
        memset(inode->data + inode->size, 0, pos-inode->size);
    }
    memcpy(inode->data+pos,buff,len);
    inode-> size = (inode->size > (pos+len)) ? inode->size : (pos+len);


    return len;
}


int vtfs_storage_truncate(ino_t ino, loff_t new_size){
    struct vtfs_inode* inode;
    if(new_size < 0){
        return -EINVAL;
    }
    inode = xa_load(&vtfs_store.inodes, ino);
    if (!inode){
        return -ENOENT;
    }
    if (!S_ISREG(inode->mode)){
        return -EINVAL;
    }
    if(new_size > inode->capacity){
        char* tmp = krealloc(inode->data,new_size, GFP_KERNEL);
        if(!tmp){
            return -ENOMEM;
        }
        inode->capacity = new_size;
        inode->data = tmp;
    }
    if (new_size > inode->size){
        memset(inode->data + inode->size,0,new_size-inode->size);
        inode->size = new_size;
    }
    if (new_size < inode->size){

        char* tmp = krealloc(inode->data,new_size, GFP_KERNEL);
        if (!tmp){
            return -ENOMEM;
        }
        inode->capacity = new_size;
        inode->data = tmp;
        inode->size = new_size;
    }
    return 0;
}

//геттер размера файла
size_t vtfs_storage_size(ino_t ino){
    struct vtfs_inode* inode;
    inode = xa_load(&vtfs_store.inodes, ino);
    if (inode){
        return inode->size;
    }
    return 0;
}



//геттер ссылок
int vtfs_storage_get_links(ino_t ino){
    struct vtfs_inode* inode;
    inode = xa_load(&vtfs_store.inodes,ino);
    if(!inode){
        return 0;
    }
    return inode->links;

}
 //ссылки
int vtfs_storage_link(ino_t parent, char name[VTFS_NAME_MAX],ino_t target){
    struct vtfs_inode *parent_inode, *target_inode;
    struct vtfs_treenod *node;

    parent_inode = xa_load(&vtfs_store.inodes, parent);
    if (!parent_inode){
        return -ENOENT; // родителя не существует (файл не найден)
    }
    target_inode = xa_load(&vtfs_store.inodes, target);
    if (!target_inode){
        return -ENOENT;
    }
    if (!S_ISREG(target_inode->mode)){
        return -EPERM;
    }

    if (!S_ISDIR(parent_inode->mode)){
        return -ENOTDIR; // родитель не директория
    }
    struct vtfs_treenod* tmp;
    list_for_each_entry(tmp, &parent_inode->children,sibling){
        if (!strcmp(tmp->name, name))
        {
            return -EEXIST;
        }
    }



    node = kzalloc(sizeof(*node), GFP_KERNEL);
    if (!node) {
        return -ENOMEM;
    }

    strscpy(node->name, name, sizeof(node->name));
    node->ino = target;
    INIT_LIST_HEAD(&node->sibling);
    list_add_tail(&node->sibling, &parent_inode->children);
    target_inode->links++;
    return 0;

}

//права
int vtfs_storage_chmod(ino_t ino,umode_t mode){

    struct vtfs_inode* inode;
    inode = xa_load(&vtfs_store.inodes,ino);
    if (!inode){
        return -ENOENT;
    }
    inode->mode = (inode->mode & S_IFMT) | (mode & S_IALLUGO);
    return 0;
}

















