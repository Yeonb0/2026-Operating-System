#ifndef FILESYS_FILESYS_H
#define FILESYS_FILESYS_H

#include <stdbool.h>
#include "filesys/off_t.h"

/* Sectors of system file inodes. */
#define FREE_MAP_SECTOR 0       /* Free map file inode sector. */
#define ROOT_DIR_SECTOR 1       /* Root directory file inode sector. */

/* Block device that contains the file system. */
extern struct block *fs_device;

void filesys_init (bool format);
void filesys_done (void);
bool filesys_create (const char *name, off_t initial_size);
struct file *filesys_open (const char *name);
bool filesys_remove (const char *name);

/* [4-2-1] 신규 선언 filesys_mkdir () · filesys_chdir ()
   목적 : mkdir · chdir 시스템 콜이 쓸 디렉터리 생성과 작업 디렉터리 변경
   입력 : path - 절대 또는 cwd 기준 상대 경로
   출력 : 성공하면 true
   참고 : 조교 슬라이드 6 · 12 - 13, Pintos manual 5.3.3
   주의 : 구현은 filesys.c, Filesys_lock 안에서 부름 */
bool filesys_mkdir (const char *path);
bool filesys_chdir (const char *path);

#endif /* filesys/filesys.h */
