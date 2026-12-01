#include "filesys/directory.h"
#include <stdio.h>
#include <string.h>
#include <list.h>
#include "filesys/filesys.h"
#include "filesys/inode.h"
#include "threads/malloc.h"

/* A directory. */
struct dir 
  {
    struct inode *inode;                /* Backing store. */
    off_t pos;                          /* Current position. */
  };

/* A single directory entry. */
struct dir_entry 
  {
    block_sector_t inode_sector;        /* Sector number of header. */
    char name[NAME_MAX + 1];            /* Null terminated file name. */
    bool in_use;                        /* In use or free? */
  };

/* Creates a directory with space for ENTRY_CNT entries in the
   given SECTOR.  Returns true if successful, false on failure. */
bool
dir_create (block_sector_t sector, size_t entry_cnt)
{
  /* [4-2-1] 수정 이력
     변경 내용 : inode_create () 에 is_dir = true 를 넘김
     변경 이유 : 디렉터리 inode 임을 디스크에 기록하기 위해
     영향 범위 : 루트 디렉터리 (do_format ()) 와 mkdir 로 만드는 디렉터리 */
  return inode_create (sector, entry_cnt * sizeof (struct dir_entry), true);
}

/* Opens and returns the directory for the given INODE, of which
   it takes ownership.  Returns a null pointer on failure. */
struct dir *
dir_open (struct inode *inode) 
{
  struct dir *dir = calloc (1, sizeof *dir);
  if (inode != NULL && dir != NULL)
    {
      dir->inode = inode;
      dir->pos = 0;
      return dir;
    }
  else
    {
      inode_close (inode);
      free (dir);
      return NULL; 
    }
}

/* Opens the root directory and returns a directory for it.
   Return true if successful, false on failure. */
struct dir *
dir_open_root (void)
{
  return dir_open (inode_open (ROOT_DIR_SECTOR));
}

/* Opens and returns a new directory for the same inode as DIR.
   Returns a null pointer on failure. */
struct dir *
dir_reopen (struct dir *dir) 
{
  return dir_open (inode_reopen (dir->inode));
}

/* Destroys DIR and frees associated resources. */
void
dir_close (struct dir *dir) 
{
  if (dir != NULL)
    {
      inode_close (dir->inode);
      free (dir);
    }
}

/* Returns the inode encapsulated by DIR. */
struct inode *
dir_get_inode (struct dir *dir) 
{
  return dir->inode;
}

/* Searches DIR for a file with the given NAME.
   If successful, returns true, sets *EP to the directory entry
   if EP is non-null, and sets *OFSP to the byte offset of the
   directory entry if OFSP is non-null.
   otherwise, returns false and ignores EP and OFSP. */
static bool
lookup (const struct dir *dir, const char *name,
        struct dir_entry *ep, off_t *ofsp) 
{
  struct dir_entry e;
  size_t ofs;
  
  ASSERT (dir != NULL);
  ASSERT (name != NULL);

  for (ofs = 0; inode_read_at (dir->inode, &e, sizeof e, ofs) == sizeof e;
       ofs += sizeof e) 
    if (e.in_use && !strcmp (name, e.name)) 
      {
        if (ep != NULL)
          *ep = e;
        if (ofsp != NULL)
          *ofsp = ofs;
        return true;
      }
  return false;
}

/* Searches DIR for a file with the given NAME
   and returns true if one exists, false otherwise.
   On success, sets *INODE to an inode for the file, otherwise to
   a null pointer.  The caller must close *INODE. */
bool
dir_lookup (const struct dir *dir, const char *name,
            struct inode **inode) 
{
  struct dir_entry e;

  ASSERT (dir != NULL);
  ASSERT (name != NULL);

  if (lookup (dir, name, &e, NULL))
    *inode = inode_open (e.inode_sector);
  else
    *inode = NULL;

  return *inode != NULL;
}

/* Adds a file named NAME to DIR, which must not already contain a
   file by that name.  The file's inode is in sector
   INODE_SECTOR.
   Returns true if successful, false on failure.
   Fails if NAME is invalid (i.e. too long) or a disk or memory
   error occurs. */
bool
dir_add (struct dir *dir, const char *name, block_sector_t inode_sector)
{
  struct dir_entry e;
  off_t ofs;
  bool success = false;

  ASSERT (dir != NULL);
  ASSERT (name != NULL);

  /* Check NAME for validity. */
  if (*name == '\0' || strlen (name) > NAME_MAX)
    return false;

  /* Check that NAME is not in use. */
  if (lookup (dir, name, NULL, NULL))
    goto done;

  /* Set OFS to offset of free slot.
     If there are no free slots, then it will be set to the
     current end-of-file.
     
     inode_read_at() will only return a short read at end of file.
     Otherwise, we'd need to verify that we didn't get a short
     read due to something intermittent such as low memory. */
  for (ofs = 0; inode_read_at (dir->inode, &e, sizeof e, ofs) == sizeof e;
       ofs += sizeof e) 
    if (!e.in_use)
      break;

  /* Write slot. */
  e.in_use = true;
  strlcpy (e.name, name, sizeof e.name);
  e.inode_sector = inode_sector;
  success = inode_write_at (dir->inode, &e, sizeof e, ofs) == sizeof e;

 done:
  return success;
}

/* [4-2-1] 신규 함수 dir_is_empty ()
   목적 : 디렉터리에 "." · ".." 밖의 항목이 있는지 확인
   입력 : inode - 확인할 디렉터리 inode
   출력 : in_use 이고 "." · ".." 가 아닌 항목이 없으면 true, 있으면 false
   참고 : 조교 슬라이드 6 · 12 - 13, Pintos manual 5.3.3
   주의 : inode_read_at () 으로 항목을 하나씩 읽음, 지역 변수는 dir_entry 하나 */
static bool
dir_is_empty (struct inode *inode)
{
  struct dir_entry e;
  off_t ofs;

  for (ofs = 0; inode_read_at (inode, &e, sizeof e, ofs) == sizeof e;
       ofs += sizeof e)
    if (e.in_use && strcmp (e.name, ".") && strcmp (e.name, ".."))
      return false;
  return true;
}

/* Removes any entry for NAME in DIR.
   Returns true if successful, false on failure,
   which occurs only if there is no file with the given NAME. */
bool
dir_remove (struct dir *dir, const char *name) 
{
  struct dir_entry e;
  struct inode *inode = NULL;
  bool success = false;
  off_t ofs;

  ASSERT (dir != NULL);
  ASSERT (name != NULL);

  /* Find directory entry. */
  if (!lookup (dir, name, &e, &ofs))
    goto done;

  /* Open inode. */
  inode = inode_open (e.inode_sector);
  if (inode == NULL)
    goto done;

  /* [4-2-1] 수정 이력
     변경 내용 : 대상이 디렉터리면 다른 곳에서 열려 있거나 (cwd 포함) 비어 있지 않을 때 실패
     변경 이유 : 열린 디렉터리 · cwd 와 비어 있지 않은 디렉터리의 삭제를 막음 (dir-rm-cwd · dir-rm-parent)
     영향 범위 : 디렉터리 삭제만, 파일 삭제 동작은 그대로
     주의 : open_cnt 에는 바로 위에서 연 1 회가 포함되므로 1 보다 크면 다른 곳에서 열린 것 */
  if (inode_is_dir (inode)
      && (inode_open_cnt (inode) > 1 || !dir_is_empty (inode)))
    goto done;

  /* Erase directory entry. */
  e.in_use = false;
  if (inode_write_at (dir->inode, &e, sizeof e, ofs) != sizeof e) 
    goto done;

  /* Remove inode. */
  inode_remove (inode);
  success = true;

 done:
  inode_close (inode);
  return success;
}

/* Reads the next directory entry in DIR and stores the name in
   NAME.  Returns true if successful, false if the directory
   contains no more entries. */
bool
dir_readdir (struct dir *dir, char name[NAME_MAX + 1])
{
  struct dir_entry e;

  while (inode_read_at (dir->inode, &e, sizeof e, dir->pos) == sizeof e) 
    {
      dir->pos += sizeof e;
      /* [4-2-1] 수정 이력
         변경 내용 : "." · ".." 항목은 건너뛰고 계속 읽음
         변경 이유 : readdir 시스템 콜은 "." 와 ".." 를 돌려주면 안 됨 (manual 5.3.3)
         영향 범위 : readdir 시스템 콜, 그 밖의 호출부 없음 */
      if (e.in_use && strcmp (e.name, ".") && strcmp (e.name, ".."))
        {
          strlcpy (name, e.name, NAME_MAX + 1);
          return true;
        } 
    }
  return false;
}

/* [4-2-1] 신규 함수 dir_seek ()
   목적 : 디렉터리의 다음 readdir 위치를 설정
   입력 : dir - 대상 디렉터리, pos - 바이트 위치
   출력 : 없음 (dir->pos 가 pos 가 됨)
   참고 : 조교 슬라이드 6 · 12 - 13, Pintos manual 5.3.3
   주의 : readdir 시스템 콜이 fd 의 file 위치를 dir 위치로 옮길 때 씀 */
void
dir_seek (struct dir *dir, off_t pos)
{
  dir->pos = pos;
}

/* [4-2-1] 신규 함수 dir_tell ()
   목적 : 디렉터리의 현재 readdir 위치를 알려 줌
   입력 : dir - 대상 디렉터리
   출력 : dir->pos
   참고 : 조교 슬라이드 6 · 12 - 13, Pintos manual 5.3.3
   주의 : readdir 시스템 콜이 읽은 뒤 위치를 fd 의 file 위치로 되돌릴 때 씀 */
off_t
dir_tell (struct dir *dir)
{
  return dir->pos;
}
