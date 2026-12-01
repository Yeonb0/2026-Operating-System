#include "filesys/inode.h"
#include <list.h>
#include <debug.h>
#include <round.h>
#include <string.h>
#include "filesys/filesys.h"
#include "filesys/free-map.h"
#include "threads/malloc.h"
/* [4-4-1] buffer cache 섹터 읽기 · 쓰기 함수를 쓰기 위해 포함 */
#include "filesys/buffer_cache.h"

/* Identifies an inode. */
#define INODE_MAGIC 0x494e4f44

/* [4-1-1] 신규 상수 DIRECT_CNT
   목적 : on-disk inode 안에 직접 담는 데이터 섹터 번호 칸 수
   입력 : 없음
   출력 : 123
   참고 : 조교 슬라이드 8 · 10 - 11, Pintos manual 5.3.2
   주의 : Direct 123 칸 + indirect · doubly_indirect · length · magic · unused 각 1 칸 = 128 워드 = 512 바이트가 되도록 맞춘 값 */
#define DIRECT_CNT 123

/* [4-1-1] 신규 상수 INDIRECT_CNT
   목적 : 인덱스 블록 (indirect 표) 하나에 들어가는 섹터 번호 칸 수
   입력 : 없음
   출력 : BLOCK_SECTOR_SIZE / sizeof (block_sector_t) = 128
   참고 : 조교 슬라이드 8 · 10 - 11, Pintos manual 5.3.2
   주의 : 표 하나가 정확히 한 섹터 크기이므로 지역 배열로 잡으면 512 바이트 */
#define INDIRECT_CNT (BLOCK_SECTOR_SIZE / sizeof (block_sector_t))

/* [4-1-1] 신규 상수 MAX_SECTORS
   목적 : inode 하나가 가리킬 수 있는 데이터 섹터 최대 개수
   입력 : 없음
   출력 : 123 + 128 + 128 * 128 = 16635 섹터 (약 8.1MB, 8MB 파일 시스템 크기 이상)
   참고 : 조교 슬라이드 8 · 10 - 11, Pintos manual 5.3.2
   주의 : 이 값을 넘는 길이로는 inode_extend () 가 아무것도 하지 않고 false 를 돌려줌 */
#define MAX_SECTORS (DIRECT_CNT + INDIRECT_CNT + INDIRECT_CNT * INDIRECT_CNT)

/* On-disk inode.
   Must be exactly BLOCK_SECTOR_SIZE bytes long. */
/* [4-1-1] 수정 이력
   변경 내용 : 연속 할당용 start 필드와 unused[125] 를 없애고
               Direct[DIRECT_CNT] · indirect · doubly_indirect 인덱스 필드와 unused[1] 로 바꿈
   변경 이유 : 연속 할당은 외부 단편화가 생기고 파일을 키울 수 없으므로 인덱스 inode 구조로 바꿈
               섹터 번호 0 은 미할당 표시로 씀 (섹터 0 은 free map inode 라 free_map_init () 에서 미리 표시되어
               free_map_allocate () 가 돌려줄 수 없음)
   영향 범위 : inode_disk 를 읽고 쓰는 inode.c 의 모든 함수, 디스크 형식 (기존 디스크 이미지와 호환되지 않음)
               전체 크기는 그대로 512 바이트라 inode_create () 의 원본 ASSERT 는 그대로 통과 */
struct inode_disk
  {
    block_sector_t Direct[DIRECT_CNT];  /* [4-1-1] 직접 데이터 섹터 번호, 0 이면 미할당 */
    block_sector_t indirect;            /* [4-1-1] indirect 표 블록 섹터 번호, 0 이면 미할당 */
    block_sector_t doubly_indirect;     /* [4-1-1] doubly indirect 표 블록 섹터 번호, 0 이면 미할당 */
    off_t length;                       /* File size in bytes. */
    unsigned magic;                     /* Magic number. */
    /* [4-2-1] 신규 필드 is_dir
       목적 : 이 inode 가 디렉터리인지 일반 파일인지 디스크에 기록
       입력 : inode_create () 의 is_dir 인자
       출력 : 0 = 파일, 1 = 디렉터리
       참고 : 조교 슬라이드 6 · 12 - 13, Pintos manual 5.3.3
       주의 : [4-1-1] 에서 남겨 둔 unused[1] 자리를 그대로 쓰므로 inode_disk 크기는 512 바이트 그대로 */
    uint32_t is_dir;
  };

/* Returns the number of sectors to allocate for an inode SIZE
   bytes long. */
static inline size_t
bytes_to_sectors (off_t size)
{
  return DIV_ROUND_UP (size, BLOCK_SECTOR_SIZE);
}

/* In-memory inode. */
struct inode 
  {
    struct list_elem elem;              /* Element in inode list. */
    block_sector_t sector;              /* Sector number of disk location. */
    int open_cnt;                       /* Number of openers. */
    bool removed;                       /* True if deleted, false otherwise. */
    int deny_write_cnt;                 /* 0: writes ok, >0: deny writes. */
    struct inode_disk data;             /* Inode content. */
  };

/* [4-1-1] 신규 함수 alloc_zeroed_sector ()
   목적 : 아직 할당되지 않은 칸에 섹터 하나를 할당하고 0 으로 채움
   입력 : sectorp - 섹터 번호 칸을 가리키는 포인터 (0 이면 미할당)
   출력 : *sectorp 가 이미 0 이 아니면 그대로 true
          0 이면 새 섹터를 받아 0 블록을 쓰고 그 번호를 *sectorp 에 넣은 뒤 true
          할당에 실패하면 *sectorp 를 0 으로 두고 false
   참고 : 조교 슬라이드 8 · 10 - 11, Pintos manual 5.3.2
   주의 : 0 블록은 static 배열이라 스택을 쓰지 않음
          free_map_allocate () 는 실패하면 *sectorp 를 건드리지 않으므로 칸은 0 으로 남음 */
static bool
alloc_zeroed_sector (block_sector_t *sectorp)
{
  static char zeros[BLOCK_SECTOR_SIZE];

  if (*sectorp != 0)
    return true;
  if (!free_map_allocate (1, sectorp))
    return false;
  /* [4-4-1] 수정 이력
     변경 내용 : 이 함수의 fs_device 직접 입출력 1 곳을 buffer cache 로 바꿈 (block_read → buffer_cache_read, block_write → buffer_cache_write)
     변경 이유 : 새로 받은 섹터를 0 으로 채우는 쓰기도 cache 를 거쳐 디스크 입출력을 줄임
     영향 범위 : alloc_zeroed_sector () 의 섹터 입출력, 인자와 나머지 동작은 그대로 */
  buffer_cache_write (*sectorp, zeros);
  return true;
}

/* [4-1-1] 신규 함수 index_to_sector ()
   목적 : 파일의 idx 번째 데이터 섹터가 디스크의 몇 번 섹터인지 찾음
   입력 : disk_inode - 찾을 inode 의 on-disk 내용
          idx - 파일 안의 데이터 섹터 순번 (0 부터)
   출력 : 데이터 섹터 번호
          idx < DIRECT_CNT 는 Direct, 다음 INDIRECT_CNT 개는 indirect 표,
          그다음은 doubly indirect 의 (idx' / 128) 번째 표의 (idx' % 128) 번째 칸
          중간 표 블록이 0 이거나 idx >= MAX_SECTORS 면 0
   참고 : 조교 슬라이드 8 · 10 - 11, Pintos manual 5.3.2
   주의 : 표는 block_read 로 읽음, 지역 배열은 512 바이트 표 하나 */
static block_sector_t
index_to_sector (const struct inode_disk *disk_inode, size_t idx)
{
  block_sector_t Table[INDIRECT_CNT];

  if (idx < DIRECT_CNT)
    return disk_inode->Direct[idx];
  idx -= DIRECT_CNT;

  if (idx < INDIRECT_CNT)
    {
      if (disk_inode->indirect == 0)
        return 0;
      /* [4-4-1] 수정 이력
         변경 내용 : 이 함수의 fs_device 직접 입출력 3 곳을 buffer cache 로 바꿈 (block_read → buffer_cache_read, block_write → buffer_cache_write)
         변경 이유 : 인덱스 표 읽기를 cache 에서 처리해 같은 표를 반복해 읽는 디스크 입출력을 줄임
         영향 범위 : index_to_sector () 의 섹터 입출력, 인자와 나머지 동작은 그대로 */
      buffer_cache_read (disk_inode->indirect, Table);
      return Table[idx];
    }
  idx -= INDIRECT_CNT;

  if (idx >= INDIRECT_CNT * INDIRECT_CNT || disk_inode->doubly_indirect == 0)
    return 0;
  buffer_cache_read (disk_inode->doubly_indirect, Table);
  if (Table[idx / INDIRECT_CNT] == 0)
    return 0;
  buffer_cache_read (Table[idx / INDIRECT_CNT], Table);
  return Table[idx % INDIRECT_CNT];
}

/* [4-1-1] 신규 함수 inode_extend ()
   목적 : 데이터 섹터 0 .. bytes_to_sectors (length) - 1 이 모두 할당되게 함
   입력 : disk_inode - 늘릴 inode 의 on-disk 내용 (Direct · indirect · doubly_indirect 칸이 바뀜)
          length - 목표 길이 (바이트)
   출력 : 모두 할당되면 true
          bytes_to_sectors (length) > MAX_SECTORS 면 아무것도 하지 않고 false
          할당이 중간에 실패하면 false (그때까지 받은 섹터는 표에 기록된 채로 남김)
   참고 : 조교 슬라이드 8 · 10 - 11, Pintos manual 5.3.2
   주의 : 이미 있는 칸 (0 이 아닌 칸) 은 건드리지 않고 빈 칸만 alloc_zeroed_sector () 로 채움
          칸을 채운 표는 block_write 로 되씀
          disk_inode->length 는 바꾸지 않음 (호출한 쪽이 성공했을 때 바꿈)
          실패 시 남은 섹터 해제는 inode_free_blocks () 가 맡음
          지역 배열은 512 바이트 표 두 개 (1KB), alloc_zeroed_sector () 의 0 블록은 static 이라 스택에 쌓이지 않음 */
static bool
inode_extend (struct inode_disk *disk_inode, off_t length)
{
  block_sector_t Table[INDIRECT_CNT];
  block_sector_t Sub[INDIRECT_CNT];
  size_t sectors = bytes_to_sectors (length);
  size_t i, j;
  bool ok = true;

  if (sectors > MAX_SECTORS)
    return false;

  /* [4-1-1] Direct 칸 */
  for (i = 0; i < sectors && i < DIRECT_CNT; i++)
    if (!alloc_zeroed_sector (&disk_inode->Direct[i]))
      return false;
  if (sectors <= DIRECT_CNT)
    return true;
  sectors -= DIRECT_CNT;

  /* [4-1-1] indirect 표 */
  if (!alloc_zeroed_sector (&disk_inode->indirect))
    return false;
  /* [4-4-1] 수정 이력
     변경 내용 : 이 함수의 fs_device 직접 입출력 6 곳을 buffer cache 로 바꿈 (block_read → buffer_cache_read, block_write → buffer_cache_write)
     변경 이유 : 인덱스 표 읽기 · 되쓰기를 cache 에서 처리해 디스크 입출력을 줄임
     영향 범위 : inode_extend () 의 섹터 입출력, 인자와 나머지 동작은 그대로 */
  buffer_cache_read (disk_inode->indirect, Table);
  for (i = 0; i < sectors && i < INDIRECT_CNT; i++)
    if (!alloc_zeroed_sector (&Table[i]))
      {
        ok = false;
        break;
      }
  buffer_cache_write (disk_inode->indirect, Table);
  if (!ok)
    return false;
  if (sectors <= INDIRECT_CNT)
    return true;
  sectors -= INDIRECT_CNT;

  /* [4-1-1] doubly indirect 표와 그 하위 표 */
  if (!alloc_zeroed_sector (&disk_inode->doubly_indirect))
    return false;
  buffer_cache_read (disk_inode->doubly_indirect, Table);
  for (i = 0; ok && i * INDIRECT_CNT < sectors; i++)
    {
      if (!alloc_zeroed_sector (&Table[i]))
        {
          ok = false;
          break;
        }
      buffer_cache_read (Table[i], Sub);
      for (j = 0; j < INDIRECT_CNT && i * INDIRECT_CNT + j < sectors; j++)
        if (!alloc_zeroed_sector (&Sub[j]))
          {
            ok = false;
            break;
          }
      buffer_cache_write (Table[i], Sub);
    }
  buffer_cache_write (disk_inode->doubly_indirect, Table);
  return ok;
}

/* [4-1-1] 신규 함수 inode_free_blocks ()
   목적 : inode 가 가진 데이터 섹터와 인덱스 표 블록을 모두 free map 에 돌려줌
   입력 : disk_inode - 해제할 inode 의 on-disk 내용
   출력 : 없음
   참고 : 조교 슬라이드 8 · 10 - 11, Pintos manual 5.3.2
   주의 : length 가 아니라 표의 0 이 아닌 칸을 기준으로 해제함
          (inode_extend () 가 실패해 길이 밖에 남긴 섹터도 해제되도록)
          inode 섹터 자체는 해제하지 않음 (inode_close () 가 따로 해제)
          지역 배열은 512 바이트 표 두 개 (1KB) */
static void
inode_free_blocks (struct inode_disk *disk_inode)
{
  block_sector_t Table[INDIRECT_CNT];
  block_sector_t Sub[INDIRECT_CNT];
  size_t i, j;

  for (i = 0; i < DIRECT_CNT; i++)
    if (disk_inode->Direct[i] != 0)
      free_map_release (disk_inode->Direct[i], 1);

  if (disk_inode->indirect != 0)
    {
      /* [4-4-1] 수정 이력
         변경 내용 : 이 함수의 fs_device 직접 입출력 3 곳을 buffer cache 로 바꿈 (block_read → buffer_cache_read, block_write → buffer_cache_write)
         변경 이유 : 인덱스 표 읽기를 cache 에서 처리해 디스크 입출력을 줄임
         영향 범위 : inode_free_blocks () 의 섹터 입출력, 인자와 나머지 동작은 그대로 */
      buffer_cache_read (disk_inode->indirect, Table);
      for (i = 0; i < INDIRECT_CNT; i++)
        if (Table[i] != 0)
          free_map_release (Table[i], 1);
      free_map_release (disk_inode->indirect, 1);
    }

  if (disk_inode->doubly_indirect != 0)
    {
      buffer_cache_read (disk_inode->doubly_indirect, Table);
      for (i = 0; i < INDIRECT_CNT; i++)
        if (Table[i] != 0)
          {
            buffer_cache_read (Table[i], Sub);
            for (j = 0; j < INDIRECT_CNT; j++)
              if (Sub[j] != 0)
                free_map_release (Sub[j], 1);
            free_map_release (Table[i], 1);
          }
      free_map_release (disk_inode->doubly_indirect, 1);
    }
}

/* Returns the block device sector that contains byte offset POS
   within INODE.
   Returns -1 if INODE does not contain data for a byte at offset
   POS. */
static block_sector_t
byte_to_sector (const struct inode *inode, off_t pos) 
{
  ASSERT (inode != NULL);
  /* [4-1-1] 수정 이력
     변경 내용 : data.start 기준 계산을 index_to_sector () 호출로 바꿈
     변경 이유 : 연속 할당이 아니라 인덱스 inode 구조가 되었으므로 표를 따라가야 함
     영향 범위 : inode_read_at () · inode_write_at () 의 섹터 계산 */
  if (pos < inode->data.length)
    return index_to_sector (&inode->data, pos / BLOCK_SECTOR_SIZE);
  else
    return -1;
}

/* List of open inodes, so that opening a single inode twice
   returns the same `struct inode'. */
static struct list open_inodes;

/* Initializes the inode module. */
void
inode_init (void) 
{
  list_init (&open_inodes);
}

/* Initializes an inode with LENGTH bytes of data and
   writes the new inode to sector SECTOR on the file system
   device.
   Returns true if successful.
   Returns false if memory or disk allocation fails. */
/* [4-2-1] 수정 이력
   변경 내용 : 매개변수 is_dir 를 추가하고 disk_inode->is_dir 에 기록
   변경 이유 : 디렉터리와 파일을 디스크 inode 에서 구별해야 함
   영향 범위 : inode.h 선언, 호출하는 dir_create () (true) · filesys_create () · free_map_create () (false) */
bool
inode_create (block_sector_t sector, off_t length, bool is_dir)
{
  struct inode_disk *disk_inode = NULL;
  bool success = false;

  ASSERT (length >= 0);

  /* If this assertion fails, the inode structure is not exactly
     one sector in size, and you should fix that. */
  ASSERT (sizeof *disk_inode == BLOCK_SECTOR_SIZE);

  disk_inode = calloc (1, sizeof *disk_inode);
  if (disk_inode != NULL)
    {
      disk_inode->length = length;
      disk_inode->magic = INODE_MAGIC;
      /* [4-2-1] 수정 이력
         변경 내용 : is_dir 인자를 disk_inode->is_dir 에 0 또는 1 로 기록
         변경 이유 : 디렉터리 여부를 디스크에 남겨 inode_is_dir () 가 읽게 함
         영향 범위 : 새로 만드는 모든 inode */
      disk_inode->is_dir = is_dir ? 1 : 0;
      /* [4-1-1] 수정 이력
         변경 내용 : free_map_allocate () 연속 할당과 0 블록 쓰기 루프를 inode_extend () 호출로 바꿈
                     실패하면 inode_free_blocks () 로 그때까지 받은 섹터를 되돌림
         변경 이유 : 인덱스 inode 구조에서는 섹터를 한 개씩 할당하고 표에 기록해야 함
                     0 채우기는 alloc_zeroed_sector () 가 맡음
         영향 범위 : 파일 · 디렉터리 · free map inode 생성 (filesys_create () · dir_create () · free_map_create ()) */
      if (inode_extend (disk_inode, length))
        {
          /* [4-4-1] 수정 이력
             변경 내용 : 이 함수의 fs_device 직접 입출력 1 곳을 buffer cache 로 바꿈 (block_read → buffer_cache_read, block_write → buffer_cache_write)
             변경 이유 : on-disk inode 쓰기를 cache 에 모아 두었다가 교체 · 종료 때 기록 (write-behind)
             영향 범위 : inode_create () 의 섹터 입출력, 인자와 나머지 동작은 그대로 */
          buffer_cache_write (sector, disk_inode);
          success = true;
        }
      else
        inode_free_blocks (disk_inode);
      free (disk_inode);
    }
  return success;
}

/* Reads an inode from SECTOR
   and returns a `struct inode' that contains it.
   Returns a null pointer if memory allocation fails. */
struct inode *
inode_open (block_sector_t sector)
{
  struct list_elem *e;
  struct inode *inode;

  /* Check whether this inode is already open. */
  for (e = list_begin (&open_inodes); e != list_end (&open_inodes);
       e = list_next (e)) 
    {
      inode = list_entry (e, struct inode, elem);
      if (inode->sector == sector) 
        {
          inode_reopen (inode);
          return inode; 
        }
    }

  /* Allocate memory. */
  inode = malloc (sizeof *inode);
  if (inode == NULL)
    return NULL;

  /* Initialize. */
  list_push_front (&open_inodes, &inode->elem);
  inode->sector = sector;
  inode->open_cnt = 1;
  inode->deny_write_cnt = 0;
  inode->removed = false;
  /* [4-4-1] 수정 이력
     변경 내용 : 이 함수의 fs_device 직접 입출력 1 곳을 buffer cache 로 바꿈 (block_read → buffer_cache_read, block_write → buffer_cache_write)
     변경 이유 : on-disk inode 읽기를 cache 에서 처리해 디스크 입출력을 줄임
     영향 범위 : inode_open () 의 섹터 입출력, 인자와 나머지 동작은 그대로 */
  buffer_cache_read (inode->sector, &inode->data);
  return inode;
}

/* Reopens and returns INODE. */
struct inode *
inode_reopen (struct inode *inode)
{
  if (inode != NULL)
    inode->open_cnt++;
  return inode;
}

/* Returns INODE's inode number. */
block_sector_t
inode_get_inumber (const struct inode *inode)
{
  return inode->sector;
}

/* Closes INODE and writes it to disk.
   If this was the last reference to INODE, frees its memory.
   If INODE was also a removed inode, frees its blocks. */
void
inode_close (struct inode *inode) 
{
  /* Ignore null pointer. */
  if (inode == NULL)
    return;

  /* Release resources if this was the last opener. */
  if (--inode->open_cnt == 0)
    {
      /* Remove from inode list and release lock. */
      list_remove (&inode->elem);
 
      /* Deallocate blocks if removed. */
      if (inode->removed) 
        {
          free_map_release (inode->sector, 1);
          /* [4-1-1] 수정 이력
             변경 내용 : data.start 부터 연속 구간을 해제하던 두 줄을 inode_free_blocks () 호출로 바꿈
             변경 이유 : 데이터 섹터가 흩어져 있고 인덱스 표 블록도 함께 해제해야 함
             영향 범위 : 삭제된 파일 · 디렉터리의 마지막 close */
          inode_free_blocks (&inode->data);
        }

      free (inode); 
    }
}

/* Marks INODE to be deleted when it is closed by the last caller who
   has it open. */
void
inode_remove (struct inode *inode) 
{
  ASSERT (inode != NULL);
  inode->removed = true;
}

/* Reads SIZE bytes from INODE into BUFFER, starting at position OFFSET.
   Returns the number of bytes actually read, which may be less
   than SIZE if an error occurs or end of file is reached. */
off_t
inode_read_at (struct inode *inode, void *buffer_, off_t size, off_t offset) 
{
  uint8_t *buffer = buffer_;
  off_t bytes_read = 0;
  uint8_t *bounce = NULL;

  while (size > 0) 
    {
      /* Disk sector to read, starting byte offset within sector. */
      block_sector_t sector_idx = byte_to_sector (inode, offset);
      int sector_ofs = offset % BLOCK_SECTOR_SIZE;

      /* Bytes left in inode, bytes left in sector, lesser of the two. */
      off_t inode_left = inode_length (inode) - offset;
      int sector_left = BLOCK_SECTOR_SIZE - sector_ofs;
      int min_left = inode_left < sector_left ? inode_left : sector_left;

      /* Number of bytes to actually copy out of this sector. */
      int chunk_size = size < min_left ? size : min_left;
      if (chunk_size <= 0)
        break;

      if (sector_ofs == 0 && chunk_size == BLOCK_SECTOR_SIZE)
        {
          /* Read full sector directly into caller's buffer. */
          /* [4-4-1] 수정 이력
             변경 내용 : 이 함수의 fs_device 직접 입출력 2 곳을 buffer cache 로 바꿈 (block_read → buffer_cache_read, block_write → buffer_cache_write)
             변경 이유 : 데이터 섹터 읽기를 cache 에서 처리해 디스크 입출력을 줄임
             영향 범위 : inode_read_at () 의 섹터 입출력, 인자와 나머지 동작은 그대로 */
          buffer_cache_read (sector_idx, buffer + bytes_read);
        }
      else 
        {
          /* Read sector into bounce buffer, then partially copy
             into caller's buffer. */
          if (bounce == NULL) 
            {
              bounce = malloc (BLOCK_SECTOR_SIZE);
              if (bounce == NULL)
                break;
            }
          buffer_cache_read (sector_idx, bounce);
          memcpy (buffer + bytes_read, bounce + sector_ofs, chunk_size);
        }
      
      /* Advance. */
      size -= chunk_size;
      offset += chunk_size;
      bytes_read += chunk_size;
    }
  free (bounce);

  return bytes_read;
}

/* Writes SIZE bytes from BUFFER into INODE, starting at OFFSET.
   Returns the number of bytes actually written, which may be
   less than SIZE if end of file is reached or an error occurs.
   (Normally a write at end of file would extend the inode, but
   growth is not yet implemented.) */
off_t
inode_write_at (struct inode *inode, const void *buffer_, off_t size,
                off_t offset) 
{
  const uint8_t *buffer = buffer_;
  off_t bytes_written = 0;
  uint8_t *bounce = NULL;

  if (inode->deny_write_cnt)
    return 0;

  /* [4-1-1] 수정 이력
     변경 내용 : 위 원본 주석의 growth 가 이제 구현됨
                 offset + size 가 현재 길이를 넘으면 inode_extend () 로 섹터를 먼저 할당하고
                 성공하면 length 를 offset + size 로 늘림
                 성공 · 실패와 상관없이 on-disk inode 를 block_write 로 갱신하고, 실패했으면 0 을 반환
     변경 이유 : EOF 너머 쓰기와 seek 뒤 쓰기 (sparse) 로 파일이 커져야 함 (file growth)
                 실패해도 표에 기록된 섹터가 디스크 inode 에 남아야 나중에 inode_free_blocks () 가 해제할 수 있음
     영향 범위 : write 시스템 콜, 디렉터리 엔트리 추가, 아래 원본 루프는 그대로이며 늘어난 길이까지 끝까지 씀 */
  if (offset + size > inode_length (inode))
    {
      bool extended = inode_extend (&inode->data, offset + size);
      if (extended)
        inode->data.length = offset + size;
      /* [4-4-1] 수정 이력
         변경 내용 : 이 함수의 fs_device 직접 입출력 4 곳을 buffer cache 로 바꿈 (block_read → buffer_cache_read, block_write → buffer_cache_write)
         변경 이유 : on-disk inode 갱신과 데이터 섹터 읽기 · 쓰기를 cache 에서 처리 (write-behind)
         영향 범위 : inode_write_at () 의 섹터 입출력, 인자와 나머지 동작은 그대로 */
      buffer_cache_write (inode->sector, &inode->data);
      if (!extended)
        return 0;
    }

  while (size > 0) 
    {
      /* Sector to write, starting byte offset within sector. */
      block_sector_t sector_idx = byte_to_sector (inode, offset);
      int sector_ofs = offset % BLOCK_SECTOR_SIZE;

      /* Bytes left in inode, bytes left in sector, lesser of the two. */
      off_t inode_left = inode_length (inode) - offset;
      int sector_left = BLOCK_SECTOR_SIZE - sector_ofs;
      int min_left = inode_left < sector_left ? inode_left : sector_left;

      /* Number of bytes to actually write into this sector. */
      int chunk_size = size < min_left ? size : min_left;
      if (chunk_size <= 0)
        break;

      if (sector_ofs == 0 && chunk_size == BLOCK_SECTOR_SIZE)
        {
          /* Write full sector directly to disk. */
          buffer_cache_write (sector_idx, buffer + bytes_written);
        }
      else 
        {
          /* We need a bounce buffer. */
          if (bounce == NULL) 
            {
              bounce = malloc (BLOCK_SECTOR_SIZE);
              if (bounce == NULL)
                break;
            }

          /* If the sector contains data before or after the chunk
             we're writing, then we need to read in the sector
             first.  Otherwise we start with a sector of all zeros. */
          if (sector_ofs > 0 || chunk_size < sector_left) 
            buffer_cache_read (sector_idx, bounce);
          else
            memset (bounce, 0, BLOCK_SECTOR_SIZE);
          memcpy (bounce + sector_ofs, buffer + bytes_written, chunk_size);
          buffer_cache_write (sector_idx, bounce);
        }

      /* Advance. */
      size -= chunk_size;
      offset += chunk_size;
      bytes_written += chunk_size;
    }
  free (bounce);

  return bytes_written;
}

/* Disables writes to INODE.
   May be called at most once per inode opener. */
void
inode_deny_write (struct inode *inode) 
{
  inode->deny_write_cnt++;
  ASSERT (inode->deny_write_cnt <= inode->open_cnt);
}

/* Re-enables writes to INODE.
   Must be called once by each inode opener who has called
   inode_deny_write() on the inode, before closing the inode. */
void
inode_allow_write (struct inode *inode) 
{
  ASSERT (inode->deny_write_cnt > 0);
  ASSERT (inode->deny_write_cnt <= inode->open_cnt);
  inode->deny_write_cnt--;
}

/* Returns the length, in bytes, of INODE's data. */
off_t
inode_length (const struct inode *inode)
{
  return inode->data.length;
}

/* [4-2-1] 신규 함수 inode_is_dir ()
   목적 : inode 가 디렉터리인지 알려 줌
   입력 : inode - 확인할 inode
   출력 : data.is_dir 가 0 이 아니면 true, 아니면 false
   참고 : 조교 슬라이드 6 · 12 - 13, Pintos manual 5.3.3
   주의 : 메모리에 있는 data 만 읽으므로 디스크 접근 없음 */
bool
inode_is_dir (const struct inode *inode)
{
  return inode->data.is_dir != 0;
}

/* [4-2-1] 신규 함수 inode_open_cnt ()
   목적 : inode 를 연 횟수를 알려 줌
   입력 : inode - 확인할 inode
   출력 : open_cnt
   참고 : 조교 슬라이드 6 · 12 - 13, Pintos manual 5.3.3
   주의 : dir_remove () 가 열려 있거나 cwd 인 디렉터리의 삭제를 막는 데 씀
          dir_remove () 자신이 연 1 회도 포함된 값 */
int
inode_open_cnt (const struct inode *inode)
{
  return inode->open_cnt;
}
