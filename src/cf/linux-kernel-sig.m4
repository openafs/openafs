AC_DEFUN([OPENAFS_LINUX_KERNEL_SIG_CHECKS],[
dnl Operation signature checks
AC_CHECK_LINUX_OPERATION([inode_operations], [follow_link], [no_nameidata],
                         [#include <linux/fs.h>],
                         [const char *],
                         [struct dentry *dentry, void **link_data])
AC_CHECK_LINUX_OPERATION([inode_operations], [put_link], [no_nameidata],
                         [#include <linux/fs.h>],
                         [void],
                         [struct inode *inode, void *link_data])
AC_CHECK_LINUX_OPERATION([inode_operations], [rename], [takes_flags],
                         [#include <linux/fs.h>],
                         [int],
                         [struct inode *oinode, struct dentry *odentry,
                         struct inode *ninode, struct dentry *ndentry,
                         unsigned int flags])
dnl Linux 5.12 added the user_namespace parameter to the several
dnl inode operations functions.
dnl Perform a generic test using the inode_op create to test for this change.
AC_CHECK_LINUX_OPERATION([inode_operations], [create], [user_namespace],
                         [#include <linux/fs.h>],
                         [int],
                         [struct user_namespace *mnt_userns,
                         struct inode *inode, struct dentry *dentry,
                         umode_t umode, bool flag])
dnl if HAVE_LINUX_INODE_OPERATIONS_CREATE_USER_NAMESPACE, create a more generic
dnl define.
AS_IF([test AS_VAR_GET([ac_cv_linux_operation_inode_operations_create_user_namespace]) = yes],
      [AC_DEFINE([IOP_TAKES_USER_NAMESPACE], 1,
                 [define if inodeops require struct user_namespace])])

dnl Linux 7.4 added the const qualifier to the mnt_idmap parameter of
dnl the various inode_operations functions.
dnl Note this check must precede other checks that use the mnt_idmap
dnl structure so that they can test with the correct qualifier for the
dnl structure.
dnl Also note that if the signature for the inode_operations create method
dnl changes, an additional test will need to be added.
dnl Note that the only location where the HAVE_LINUX_INODE_OPERATIONS_CREATE_CONST_MNT_IDMAP
dnl is used within the source tree outside the autoconf tests is where the
dnl afs_mnt_idmap_t typedef is defined in src/afs/LINUX/osi_machdep.h
AC_CHECK_LINUX_OPERATION([inode_operations], [create], [const_mnt_idmap],
                         [#include <linux/fs.h>],
                         [int],
                         [const struct mnt_idmap *idmap,
                         struct inode *inode, struct dentry *dentry,
                         umode_t umode])

dnl Linux 6.3 replaced the user_namespace parameter with mnt_idmap for
dnl the inode operations functions.
AC_CHECK_LINUX_OPERATION([inode_operations], [create], [mnt_idmap],
                         [#include <linux/fs.h>
                          #if defined(HAVE_LINUX_INODE_OPERATIONS_CREATE_CONST_MNT_IDMAP)
                          typedef const struct mnt_idmap afs_mnt_idmap_t;
                          #else
                          typedef struct mnt_idmap afs_mnt_idmap_t;
                          #endif],
                         [int],
                         [afs_mnt_idmap_t *idmap,
                         struct inode *inode, struct dentry *dentry,
                         umode_t umode, bool flag])

dnl Linux 6.15 changed the return value for inode_operations.mkdir to a struct dentry *
AC_CHECK_LINUX_OPERATION([inode_operations], [mkdir], [return_dentry],
                         [#include <linux/fs.h>
                          #if defined(HAVE_LINUX_INODE_OPERATIONS_CREATE_CONST_MNT_IDMAP)
                          typedef const struct mnt_idmap afs_mnt_idmap_t;
                          #else
                          typedef struct mnt_idmap afs_mnt_idmap_t;
                          #endif],
                         [struct dentry *],
                         [afs_mnt_idmap_t *idmap,
                         struct inode *inode, struct dentry *dentry,
                         umode_t umode])

dnl Linux 7.3 removed the excl flag from inodeop create operations
AC_CHECK_LINUX_OPERATION([inode_operations], [create], [noexcl],
                         [#include <linux/fs.h>
                          #if defined(HAVE_LINUX_INODE_OPERATIONS_CREATE_CONST_MNT_IDMAP)
                          typedef const struct mnt_idmap afs_mnt_idmap_t;
                          #else
                          typedef struct mnt_idmap afs_mnt_idmap_t;
                          #endif],
                         [int],
                         [afs_mnt_idmap_t *idmap,
                         struct inode *inode, struct dentry *dentry,
                         umode_t umode])

dnl if either HAVE_LINUX_INODE_OPERATIONS_CREATE_MNT_IDMAP or
dnl HAVE_LINUX_INODE_OPERATIONS_CREATE_NOEXCL then create a more generic define.
AS_IF([test "$ac_cv_linux_operation_inode_operations_create_mnt_idmap" = "yes" || \
       test "$ac_cv_linux_operation_inode_operations_create_noexcl" = "yes"],
      [AC_DEFINE([IOP_TAKES_MNT_IDMAP], 1,
                 [define if inodeops require struct mnt_idmap])])

])