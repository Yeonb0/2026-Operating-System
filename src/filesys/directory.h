#ifndef FILESYS_DIRECTORY_H
#define FILESYS_DIRECTORY_H

#include <stdbool.h>
#include <stddef.h>
#include "devices/block.h"
/* [4-2-1] dir_seek () · dir_tell () 선언의 off_t 를 위해 포함 */
#include "filesys/off_t.h"

/* Maximum length of a file name component.
   This is the traditional UNIX maximum length.
   After directories are implemented, this maximum length may be
   retained, but much longer full path names must be allowed. */
#define NAME_MAX 14

struct inode;

/* Opening and closing directories. */
bool dir_create (block_sector_t sector, size_t entry_cnt);
struct dir *dir_open (struct inode *);
struct dir *dir_open_root (void);
struct dir *dir_reopen (struct dir *);
void dir_close (struct dir *);
struct inode *dir_get_inode (struct dir *);

/* Reading and writing. */
bool dir_lookup (const struct dir *, const char *name, struct inode **);
bool dir_add (struct dir *, const char *name, block_sector_t);
bool dir_remove (struct dir *, const char *name);
bool dir_readdir (struct dir *, char name[NAME_MAX + 1]);

/* [4-2-1] 신규 선언 dir_seek () · dir_tell ()
   목적 : readdir 시스템 콜이 fd 위치와 디렉터리 읽기 위치를 맞추게 함
   입력 : dir, pos
   출력 : dir_tell - 현재 위치
   참고 : 조교 슬라이드 6 · 12 - 13, Pintos manual 5.3.3
   주의 : 구현은 directory.c */
void dir_seek (struct dir *, off_t);
off_t dir_tell (struct dir *);

#endif /* filesys/directory.h */
