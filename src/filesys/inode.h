#ifndef FILESYS_INODE_H
#define FILESYS_INODE_H

#include <stdbool.h>
#include "filesys/off_t.h"
#include "devices/block.h"

struct bitmap;

void inode_init (void);
/* [4-2-1] 수정 이력
   변경 내용 : inode_create () 에 bool is_dir 매개변수 추가
   변경 이유 : 디렉터리 여부를 디스크 inode 에 기록하기 위해
   영향 범위 : dir_create () · filesys_create () · free_map_create () 호출부 */
bool inode_create (block_sector_t sector, off_t length, bool is_dir);
struct inode *inode_open (block_sector_t);
struct inode *inode_reopen (struct inode *);
block_sector_t inode_get_inumber (const struct inode *);
void inode_close (struct inode *);
void inode_remove (struct inode *);
off_t inode_read_at (struct inode *, void *, off_t size, off_t offset);
off_t inode_write_at (struct inode *, const void *, off_t size, off_t offset);
void inode_deny_write (struct inode *);
void inode_allow_write (struct inode *);
off_t inode_length (const struct inode *);

/* [4-2-1] 신규 선언 inode_is_dir () · inode_open_cnt ()
   목적 : directory.c · filesys.c · syscall.c 에서 디렉터리 여부와 연 횟수를 확인
   입력 : inode
   출력 : inode_is_dir - 디렉터리면 true, inode_open_cnt - open_cnt
   참고 : 조교 슬라이드 6 · 12 - 13, Pintos manual 5.3.3
   주의 : 구현은 inode.c */
bool inode_is_dir (const struct inode *);
int inode_open_cnt (const struct inode *);

#endif /* filesys/inode.h */
