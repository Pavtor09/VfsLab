#include "linux/capability.h"
#include "linux/gfp_types.h"
#include "linux/memcontrol.h"
#include "linux/rculist.h"
#include "linux/string.h"
#include "storage.h"
#include "linux/types.h"
#include <linux/init.h>
#include <linux/module.h>
#include <linux/printk.h>
#include <linux/fs.h>
#include <linux/fs_context.h>
#include <linux/dcache.h>
#include <linux/list.h>
#include <linux/slab.h>
#include <linux/uaccess.h>


#define MODULE_NAME "vtfs"


MODULE_LICENSE("GPL");
MODULE_AUTHOR("secs-dev");
MODULE_DESCRIPTION("A simple FS kernel module");

#define LOG(fmt, ...) pr_info("[" MODULE_NAME "]: " fmt, ##__VA_ARGS__)

static struct inode* vtfs_get_inode( struct super_block* sb, const struct inode* dir, umode_t mode, ino_t i_ino);

//static ino_t next_ino = 1002;






//18 проверка прав и изменение метаданных
static int vtfs_setattr(struct mnt_idmap *idmap, struct dentry* dentry, struct iattr *attr){
  int err = setattr_prepare(idmap,dentry,attr);
  if (err){
    return err;
  }
  if (attr->ia_valid & ATTR_SIZE){
    err = vtfs_storage_truncate(dentry->d_inode->i_ino,attr->ia_size);
    if (err){
      return err;
    }
    i_size_write(dentry->d_inode,attr->ia_size);
  }
  if (attr->ia_valid & ATTR_MODE){
    err = vtfs_storage_chmod(dentry->d_inode->i_ino,attr->ia_mode);
    if (err){
      return err;
    }
  }

  setattr_copy(idmap,dentry->d_inode,attr);
  mark_inode_dirty(dentry->d_inode);
  return 0;
}

//19 ссылки
static int vtfs_link(struct dentry * old_dentry ,struct inode * new_dir ,struct dentry * new_dentry){
  struct inode* inode = d_inode(old_dentry);
  char name[VTFS_NAME_MAX];
  strscpy(name,(const char*)new_dentry->d_name.name,VTFS_NAME_MAX);
  int err;
  err = vtfs_storage_link(new_dir->i_ino,name,inode->i_ino);
  if (err){
    return err;
  }
  inc_nlink(inode);
  ihold(inode);
  d_instantiate(new_dentry, inode);
  return 0;
}

//9. позволяет сопоставлять файлы с их inode

static struct dentry* vtfs_lookup(struct inode* parent_inode, struct dentry* child_dentry, unsigned int flags){
//пока просто сгенерим inode
  const char *name = (const char*)child_dentry -> d_name.name;
  ino_t ino;
  umode_t mode;
  struct inode* inode;

  int err = vtfs_storage_lookup(parent_inode->i_ino,name,&ino, &mode);
  if (err == -ENOENT){
      return NULL;
  }
  if (err){
    return ERR_PTR(err);
  }
  inode = vtfs_get_inode(parent_inode->i_sb,parent_inode,mode,ino);
  if (!inode){
    return ERR_PTR(-ENOMEM);
  }
  d_add(child_dentry, inode);
  return NULL;
}

//10. создание файла
static int vtfs_create(struct mnt_idmap* idmap,struct inode* parent_inode, struct dentry* child_dentry, umode_t mode, bool b){
  ino_t next_ino = 0;
  int err;
  char name[VTFS_NAME_MAX];
  strscpy(name,(const char*) child_dentry->d_name.name,VTFS_NAME_MAX);
  err = vtfs_storage_create(parent_inode->i_ino,name, S_IFREG | mode ,&next_ino);
  if (err){
    return err;
  }
  struct inode* inode = vtfs_get_inode(parent_inode->i_sb,parent_inode,S_IFREG| mode,next_ino);
  if (!inode){
    vtfs_storage_unlink(parent_inode->i_ino,name);
    return -ENOMEM;
  }
  d_add(child_dentry,inode);
  return 0;
}

//11. удаление файла
static int vtfs_unlink (struct inode* inode,struct dentry* dentry){
  ino_t parent_ino = inode->i_ino;
  char name[VTFS_NAME_MAX];
  strscpy(name,(const char*)dentry->d_name.name,VTFS_NAME_MAX);
  int err = vtfs_storage_unlink(parent_ino,name);
  if (err){
    return err;
  }
  drop_nlink(d_inode(dentry));
return 0;
}

//14 создание директории
static struct dentry* vtfs_mkdir(struct mnt_idmap* map, struct inode* inode,struct dentry* dentry, umode_t mode){
  struct inode* dir_inode;
  ino_t dir_ino;
  int err;
  char name[VTFS_NAME_MAX];
  strscpy(name,(const char*) dentry->d_name.name,VTFS_NAME_MAX);
  err = vtfs_storage_create(inode->i_ino,name,S_IFDIR | mode, &dir_ino);
  if (err){
    return ERR_PTR(err);
  }
  dir_inode = vtfs_get_inode(inode->i_sb,inode,S_IFDIR | mode,dir_ino);
  if(!dir_inode){
    vtfs_storage_rmdir(inode->i_ino,name);
    return ERR_PTR(-ENOMEM);
  }
  set_nlink(dir_inode,2);
  inc_nlink(inode);
  d_add(dentry,dir_inode);
  return NULL;
}

//15. удаление директории
static int vtfs_rmdir(struct inode* parent_inode,struct dentry* child_dentry){
  ino_t parent_ino;
  char name[VTFS_NAME_MAX];
  int err;
  parent_ino = parent_inode->i_ino;
  strscpy(name,(const char*)child_dentry->d_name.name);
  err = vtfs_storage_rmdir(parent_ino, name);
  if (err){
    return err;
  }
  clear_nlink(d_inode(child_dentry));
  drop_nlink(parent_inode);
  return 0;
}
//8. операции с inode
struct inode_operations vtfs_i_op = {
  .lookup = vtfs_lookup,
  .create = vtfs_create,
  .unlink = vtfs_unlink,
  .mkdir = vtfs_mkdir,
  .rmdir = vtfs_rmdir,
  .setattr = vtfs_setattr,
  .link = vtfs_link,
};



//13. вывод файлов
static int vtfs_iterate(struct file* flip, struct dir_context* ctx){
  char fname[VTFS_NAME_MAX];
  struct dentry* dentry = flip->f_path.dentry;
  struct inode* inode = dentry->d_inode;
  ino_t ino;
  umode_t mode;
  int err;

  if(!dir_emit_dots(flip,ctx)){
    return 0;
  }

  while(true){
    err = vtfs_storage_child_at(inode->i_ino,ctx->pos-2,fname,&ino,&mode);
    if (err == -ENOENT){
      return 0;
    }
    if (err){
      return err;
    }
    if (!dir_emit(ctx,fname,strlen(fname), ino, S_ISDIR(mode) ? DT_DIR : DT_REG)){
      return 0;
    }
    ctx->pos++;
  }
  return 0;
}

//16 чтение
static ssize_t vtfs_read(struct file * flip, char __user * usr, size_t size, loff_t * pos){
  struct inode* inode = file_inode(flip);
  ino_t ino = inode->i_ino;
  ssize_t res;
  char* buff;
  size_t err;
  buff = kmalloc(size,GFP_KERNEL);
  if (!buff){
    kfree(buff);
    return -ENOMEM;
  }
  res = vtfs_storage_read(ino,*pos,buff,size);
  if (res < 0){
    kfree(buff);
    return res;
  }
  err = copy_to_user(usr,buff,res);
  if (err > 0){
    kfree(buff);
    return -EFAULT;
  }
  kfree(buff);
  *pos += res;
  return res;
}

//17 запись
static ssize_t vtfs_write (struct file * flip, const char __user * usr, size_t size, loff_t * pos){
  struct inode* inode;
  inode = file_inode(flip);
  ino_t ino = inode->i_ino;
  if (*pos < 0){
    return -EINVAL;
  }
  ssize_t offset = (flip->f_flags & O_APPEND) ? i_size_read(inode) : *pos;
  char* buff;
  buff = kmalloc(size,GFP_KERNEL);
  if(!buff){
    kfree(buff);
    return -ENOMEM;
  }
  ssize_t err = copy_from_user(buff, usr, size);
  if (err > 0){
    kfree(buff);
    return -EFAULT;
  }
  ssize_t res = vtfs_storage_write(ino,offset,buff,size);
  if (res < 0){
    kfree(buff);
    return res;
  }
  kfree(buff);
  *pos = offset + res;
  if (*pos > i_size_read(inode)){
    i_size_write(inode,*pos);
  }
  return res;
}


//12. операции с файлами
struct file_operations vtfs_i_reg_fop = {
  .read = vtfs_read,
  .write = vtfs_write,
};

struct file_operations vtfs_i_dir_fop = {
  .iterate_shared = vtfs_iterate,
};

// 7. создание inode
static struct inode* vtfs_get_inode( struct super_block* sb, const struct inode* dir, umode_t mode, ino_t i_ino) {
  struct inode *inode = iget_locked(sb,i_ino);
  if (!inode){
  return NULL;
  }
  if(inode_state_read_once(inode) & I_NEW){
    inode_init_owner(&nop_mnt_idmap,inode,dir,mode);
    // когда мы создаём корень у нас нет родителя, и dir у нас null
    // nop_mnt_idmap как я понил мапит UID, наприммер в докере, к UID на основной системе 1:1. Это поле нужно для того, чтобы если кто-то хакнул контейнер, он не получил доступ к самой машине.
    inode -> i_size = vtfs_storage_size(i_ino);
    if (S_ISDIR(mode)){
      set_nlink(inode,2);
    }else{
      set_nlink(inode,vtfs_storage_get_links(i_ino));
    }
    inode -> i_ino = i_ino; // ino это номер inode
    inode -> i_op = &vtfs_i_op;
    if (S_ISDIR(mode)){
    inode -> i_fop = &vtfs_i_dir_fop;
    }else{
      inode -> i_fop = &vtfs_i_reg_fop;
    }
    unlock_new_inode(inode);
  }



  return inode;
};

// 6. заполнение супер блока
static int vtfs_fill_super(struct super_block *sb, struct fs_context *vtfs_fs_context)
{
  ino_t root_ino;
  int err;
  err = vtfs_storage_create_root(&root_ino);
  if (err){
    return err;
  }
  struct inode* inode = vtfs_get_inode(sb, NULL, S_IFDIR | 0777, root_ino); // S_IFDIR это константа указывающая на то что это директория, и ещё мы даём полные права на использование 777
  sb -> s_root = d_make_root(inode); // создаём и присваиваем корень суперблоку
  if (sb -> s_root == NULL){
    return -ENOMEM; // это out of memory
  }
  //struct vtfs_node* node = kmalloc(sizeof(struct vtfs_node), GFP_KERNEL);
  //INIT_LIST_HEAD(&node -> childern); // создаём корень в RAM
  printk(KERN_INFO "return 0\n");
  return 0;
}

//5. создаём дерево через хелпер
static int vtfs_get_tree(struct fs_context* vtfs_fs_context)
{
  return get_tree_nodev(vtfs_fs_context, vtfs_fill_super);
}


//4. это список возможных операций, я никаких кроме заполнения дерева не знаю
struct fs_context_operations vtfs_context_operations = {
  .get_tree = vtfs_get_tree,
};

//3. заполняем контекст, по сути это пока только один колл бек для создания корня
static int vtfs_init_fs_context (struct fs_context* vtfs_fs_context)
{
  vtfs_fs_context -> ops = &vtfs_context_operations;
  return 0;
}

//освобожение ресурсов
static void vtfs_kill_sb(struct super_block *sb)
{
  kill_anon_super(sb);
  printk(KERN_INFO "Killed super block");
  vtfs_storage_destroy(); // удаляем наши данные из ram ---- для сервера удалить
}

//2. тут мы заполняем название и контекст для будущего суперблока
struct file_system_type vtfs_fs_type = {
  .name = "vtfs",
  .init_fs_context = vtfs_init_fs_context,
  .kill_sb = vtfs_kill_sb,
};


//1. регистрация fs
static int __init vtfs_init(void) {
  int ret = register_filesystem(&vtfs_fs_type);
  if (ret != 0){
    LOG("Failed to register file system: %d\n", ret);
    return ret;
  }
  LOG("VTFS joined the kernel\n");
  return 0;
}

static void __exit vtfs_exit(void) {
  unregister_filesystem(&vtfs_fs_type);
  LOG("VTFS left the kernel\n");
}

module_init(vtfs_init);
module_exit(vtfs_exit);
