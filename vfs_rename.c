// Minimal example Linux kernel module

#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/fs.h>
#include <linux/dcache.h>
#include <linux/slab.h>
#include <linux/string.h>
#include <linux/kprobes.h>
#include <linux/mutex.h>
#include <linux/proc_fs.h>
#include <linux/seq_file.h>
#include <linux/rbtree.h>

//#include <linux/file.h>
//#include <linux/namei.h>
//#include <linux/syscalls.h>
//#include <linux/uaccess.h>

MODULE_LICENSE("GPL");
MODULE_AUTHOR("Your Name");
MODULE_DESCRIPTION("VFS rename controller module");

/* Прототипы функций */
static int __init vfs_rename_init(void);
static void __exit vfs_rename_exit(void);
static int is_txt_file(const struct dentry *dentry);

/* ================ КОНФИГУРАЦИЯ ================ */
#define CONFIG_PATH "/etc/vfs_rename.conf"
#define PROC_ENTRY_NAME "vfs_rename_config"

/* ================ КОНФИГУРАЦИЯ ================ */
#define PROC_ENTRY_NAME "vfs_rename_config"

/* Структура для хранения записи конфигурации */
struct config_entry {
    struct rb_node node;
    unsigned long inode_num;        /* Номер inode */
    unsigned int mode_mask;          /* Маска для сравнения с i_mode (первые 16 бит) */
};

/* Контекст модуля */
static struct module_context {
    struct rb_root config_root;     /* RB-дерево конфигурации */
    struct mutex config_lock;       /* Мьютекс для синхронизации */
    struct proc_dir_entry *proc_entry;
} ctx = {
    .config_root = RB_ROOT,
};

/* ================ RB-ДЕРЕВО ================ */
static struct config_entry *find_config_entry(unsigned long inode_num)
{
    struct rb_node *node = ctx.config_root.rb_node;

    while (node) {
        struct config_entry *entry = rb_entry(node, struct config_entry, node);

        if (inode_num < entry->inode_num)
            node = node->rb_left;
        else if (inode_num > entry->inode_num)
            node = node->rb_right;
        else
            return entry;
    }
    return NULL;
}

static int add_config_entry(unsigned long inode_num, unsigned int mode_mask)
{
    struct rb_node **new = &ctx.config_root.rb_node;
    struct rb_node *parent = NULL;
    struct config_entry *entry;

    while (*new) {
        entry = rb_entry(*new, struct config_entry, node);
        parent = *new;

        if (inode_num < entry->inode_num)
            new = &(*new)->rb_left;
        else if (inode_num > entry->inode_num)
            new = &(*new)->rb_right;
        else {
            entry->mode_mask = mode_mask;
            return 0;
        }
    }

    entry = kmalloc(sizeof(*entry), GFP_KERNEL);
    if (!entry)
        return -ENOMEM;

    entry->inode_num = inode_num;
    entry->mode_mask = mode_mask;

    rb_link_node(&entry->node, parent, new);
    rb_insert_color(&entry->node, &ctx.config_root);

    return 0;
}

static void clear_config_tree(void)
{
    struct rb_node *node;

    while ((node = rb_first(&ctx.config_root))) {
        struct config_entry *entry = rb_entry(node, struct config_entry, node);
        rb_erase(node, &ctx.config_root);
        kfree(entry);
    }
}

/* ================ PROC FS ИНТЕРФЕЙС ================ */
static int proc_show(struct seq_file *m, void *v)
{
    struct rb_node *node;

    seq_printf(m, "# VFS Rename Configuration\n");
    seq_printf(m, "# Format: <inode> <mode_mask (octal)>\n");
    seq_printf(m, "# Example: 123456 0755\n\n");

    mutex_lock(&ctx.config_lock);
    for (node = rb_first(&ctx.config_root); node; node = rb_next(node)) {
        struct config_entry *entry = rb_entry(node, struct config_entry, node);
        seq_printf(m, "%lu %04o\n", entry->inode_num, entry->mode_mask);
    }
    mutex_unlock(&ctx.config_lock);

    return 0;
}

static ssize_t proc_write(struct file *file, const char __user *ubuf, size_t count, loff_t *ppos)
{
    char *kbuf;
    unsigned long inode_num;
    unsigned int mode_mask;
    int ret;

    if (count > PAGE_SIZE)
        return -EINVAL;

    kbuf = kmalloc(count + 1, GFP_KERNEL);
    if (!kbuf)
        return -ENOMEM;

    if (copy_from_user(kbuf, ubuf, count)) {
        kfree(kbuf);
        return -EFAULT;
    }
    kbuf[count] = '\0';

    if (sscanf(kbuf, "add %lu %i", &inode_num, &mode_mask) == 2) {
        mutex_lock(&ctx.config_lock);
        ret = add_config_entry(inode_num, mode_mask);
        mutex_unlock(&ctx.config_lock);
        if (ret == 0) {
            printk(KERN_INFO "VFS_RENAME: Added inode %lu with mode_mask 0%o\n", inode_num, mode_mask);
            ret = count;
        } else {
            ret = -ENOMEM;
        }
    } else {
        printk(KERN_WARNING "VFS_RENAME: Invalid command: %s\n", kbuf);
        ret = -EINVAL;
    }

    kfree(kbuf);
    return ret;
}

static int proc_open(struct inode *inode, struct file *file)
{
    return single_open(file, proc_show, NULL);
}

static const struct proc_ops proc_fops = {
    .proc_open = proc_open,
    .proc_read = seq_read,
    .proc_write = proc_write,
    .proc_release = single_release,
};

/* ================ ПРОВЕРКА РАЗРЕШЕНИЙ ================ */
static int is_txt_file(const struct dentry *dentry)
{
    if (!dentry || !dentry->d_inode)
        return 0;

    if (!S_ISREG(dentry->d_inode->i_mode))
        return 0;

    const char *name = dentry->d_name.name;
    int len = dentry->d_name.len;

    if (len < 5)
        return 0;

    const char *ext = name + len - 4;
    return (ext[0] == '.' &&
            (ext[1] == 't' || ext[1] == 'T') &&
            (ext[2] == 'x' || ext[2] == 'X') &&
            (ext[3] == 't' || ext[3] == 'T'));
}

/* ================ KPROBE ДЛЯ do_renameat2 ================ */
static int renameat2_handler(struct kprobe *p, struct pt_regs *regs)
{
    struct dentry *old_dentry;
    unsigned long inode_num;
    umode_t i_mode;
    struct config_entry *entry;

    printk(KERN_ALERT "VFS_RENAME: HANDLER CALLED!\n");

    /* В do_renameat2 old_dentry - это 5-й аргумент, в R8 на x86_64 */
#ifdef __x86_64
    old_dentry = (struct dentry *)regs->r8;
    printk(KERN_ALERT "VFS_RENAME: R8 = 0x%lx\n", regs->r8);
#else
    #error "Unsupported architecture"
#endif

    if (!old_dentry) {
        printk(KERN_ALERT "VFS_RENAME: old_dentry is NULL\n");
        return 0;
    }

    printk(KERN_ALERT "VFS_RENAME: old_dentry = %px\n", old_dentry);

    if (!old_dentry->d_inode) {
        printk(KERN_ALERT "VFS_RENAME: d_inode is NULL\n");
        return 0;
    }

    printk(KERN_ALERT "VFS_RENAME: File name: %pd, inode: %lu\n",
           old_dentry, old_dentry->d_inode->i_ino);

    /* Проверяем только .txt файлы */
    if (!is_txt_file(old_dentry)) {
        printk(KERN_ALERT "Не текстовый файл");
        return 0;
    }

    inode_num = old_dentry->d_inode->i_ino;
    i_mode = old_dentry->d_inode->i_mode;

    /* Ищем в конфигурации */
    mutex_lock(&ctx.config_lock);
    entry = find_config_entry(inode_num);
    mutex_unlock(&ctx.config_lock);

    if (entry) {
        printk(KERN_ALERT "VFS_RENAME: Checking inode %lu. i_mode=0%o, mask=0%o\n",
               inode_num, i_mode, entry->mode_mask);

        if ((i_mode & 0xFFFF) == (entry->mode_mask & 0xFFFF)) {
            printk(KERN_ALERT "VFS_RENAME: BLOCKED rename for inode %lu\n", inode_num);
            regs->ax = -EPERM;
            return 1;
        }
    }

    return 0;
}

static struct kprobe kp = {
    .symbol_name = "do_renameat2",
    .pre_handler = renameat2_handler,
};

/* ================ ИНИЦИАЛИЗАЦИЯ/ВЫГРУЗКА ================ */
static int __init vfs_rename_init(void)
{
    int ret;

    printk(KERN_INFO "VFS_RENAME: Module loading\n");

    mutex_init(&ctx.config_lock);

    ctx.proc_entry = proc_create(PROC_ENTRY_NAME, 0666, NULL, &proc_fops);
    if (!ctx.proc_entry) {
        printk(KERN_ERR "VFS_RENAME: Failed to create proc entry\n");
        return -ENOMEM;
    }

    ret = register_kprobe(&kp);
    if (ret < 0) {
        printk(KERN_ERR "VFS_RENAME: Failed to register kprobe (error %d)\n", ret);
        remove_proc_entry(PROC_ENTRY_NAME, NULL);
        return ret;
    }

    printk(KERN_INFO "VFS_RENAME: Module loaded successfully. Use /proc/%s to configure.\n", PROC_ENTRY_NAME);
    return 0;
}

static void __exit vfs_rename_exit(void)
{
    unregister_kprobe(&kp);
    remove_proc_entry(PROC_ENTRY_NAME, NULL);

    mutex_lock(&ctx.config_lock);
    clear_config_tree();
    mutex_unlock(&ctx.config_lock);

    printk(KERN_INFO "VFS_RENAME: Module unloaded\n");
}

module_init(vfs_rename_init);
module_exit(vfs_rename_exit);