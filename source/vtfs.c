#include <linux/init.h>
#include <linux/module.h>
#include <linux/printk.h>
#include <linux/fs.h>
#include <linux/fs_context.h>
#include <linux/dcache.h>


#define MODULE_NAME "vtfs"


MODULE_LICENSE("GPL");
MODULE_AUTHOR("secs-dev");
MODULE_DESCRIPTION("A simple FS kernel module");

#define LOG(fmt, ...) pr_info("[" MODULE_NAME "]: " fmt, ##__VA_ARGS__)

static struct inode* vtfs_get_inode( struct super_block* sb, const struct inode* dir, umode_t mode, int i_ino);




//позволяет сопоставлять файлы с их inode

static struct dentry* vtfs_lookup(struct inode* parent_inode, struct dentry* child_dentry, unsigned int flags){
//пока просто сгенерим inode
  const char *name = child_dentry -> d_name.name;
  if (parent_inode->i_ino == 1000 && !strcmp(name ,"test.txt")){
    d_add(child_dentry, vtfs_get_inode(parent_inode->i_sb,parent_inode,S_IFREG | 0777, 1001)); // присваиваем inode 1001 к фейковому файлу и кэшируем (d_add сам присваивает inode к child_dentry)
  }

  return NULL;
}

// операции с inode
// пока только находить inode
struct inode_operations vtfs_i_op = {
  .lookup = vtfs_lookup,
};

//вывод файлов
static int vtfs_iterate(struct file* flip, struct dir_context* ctx){
  char fsname[128];
  struct dentry* dentry = flip->f_path.dentry;
  struct inode* inode = dentry->d_inode;
  unsigned long offset = ctx->pos;
  int stored = 0;
  ino_t ino = inode->i_ino;
  unsigned char ftype;
  ino_t dino;
  while (true){
    if(ino == 1000){
      if (offset == 0){
        strcpy(fsname,".");
        ftype = DT_DIR;
        dino = ino;

      } else if (offset == 1){
        strcpy(fsname, "..");
        ftype = DT_DIR;
        dino = dentry->d_parent->d_inode->i_ino;

      } else if (offset == 2){
        strcpy(fsname,"test.txt");
        ftype = DT_REG;
        dino = 1001;

      }else{
        return stored;
      }
      if (!dir_emit(ctx,fsname,strlen(fsname),dino, ftype)){
        return 0;
      }
      offset +=1 ;
      ctx->pos += 1;
    }
    else{
      return 0;
    }
  }
}

//операции с файлами
struct file_operations vtfs_i_fop = {
 .iterate_shared = vtfs_iterate,
};


static struct inode* vtfs_get_inode( struct super_block* sb, const struct inode* dir, umode_t mode, int i_ino) {
  struct inode *inode = new_inode(sb);
  if (inode != NULL){
    inode_init_owner(&nop_mnt_idmap,inode,dir,mode); // как же классно что сигнатура отличается от того что в задании, и мне нужно рыться в исходниках
    // когда мы создаём корень у нас нет родителя, и dir у нас null
    // nop_mnt_idmap как я понил мапит UID, наприммер в докере, к UID на основной системе 1:1. Это поле нужно для того, чтобы если кто-то хакнул контейнер, он не получил доступ к самой машине.
    inode -> i_ino = i_ino; // ino это номер inode, в задани это 1000
    inode -> i_op = &vtfs_i_op;
    inode -> i_fop = &vtfs_i_fop;

  }

  return inode;
};

static int vtfs_fill_super(struct super_block *sb, struct fs_context *vtfs_fs_context)
{
  struct inode* inode = vtfs_get_inode(sb, NULL, S_IFDIR | 0777, 1000); // S_IFDIR это константа указывающая на то что это директория, и ещё мы даём полные права на использование 777
  sb -> s_root = d_make_root(inode); // создаём и присваиваем корень суперблоку
  if (sb -> s_root == NULL){
    return -ENOMEM; // это out of memory
  }
  printk(KERN_INFO "return 0\n");
  return 0;
}

// создаём дерево через хелпер
static int vtfs_get_tree(struct fs_context* vtfs_fs_context)
{
  return get_tree_nodev(vtfs_fs_context, vtfs_fill_super);
}


// это список возможных операций, я никаких кроме заполнения дерева не знаю
struct fs_context_operations vtfs_context_operations = {
  .get_tree = vtfs_get_tree,
};

// заполняем контекст, по сути это пока только один колл бек для создания корня
static int vtfs_init_fs_context (struct fs_context* vtfs_fs_context)
{
  vtfs_fs_context -> ops = &vtfs_context_operations;
  return 0;
}


static void vtfs_kill_sb(struct super_block *sb)
{
  kill_anon_super(sb);
  printk(KERN_INFO "Killed super block");
}

// тут мы заполняем название и контекст для будущего суперблока
struct file_system_type vtfs_fs_type = {
  .name = "vtfs",
  .init_fs_context = vtfs_init_fs_context,
  .kill_sb = vtfs_kill_sb,
};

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
