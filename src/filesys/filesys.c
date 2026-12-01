#include "filesys/filesys.h"
#include <debug.h>
#include <stdio.h>
#include <string.h>
#include "filesys/file.h"
#include "filesys/free-map.h"
#include "filesys/inode.h"
#include "filesys/directory.h"
/* [4-2-1] resolve_path () 의 경로 사본 malloc · free 를 위해 포함 */
#include "threads/malloc.h"
/* [4-2-1] resolve_path () · filesys_chdir () 의 thread_current ()->Cwd 접근을 위해 포함 */
#include "threads/thread.h"
/* [4-4-1] buffer_cache_init () · buffer_cache_terminate () 를 위해 포함 */
#include "filesys/buffer_cache.h"

/* Partition that contains the file system. */
struct block *fs_device;

static void do_format (void);

/* [4-2-1] 신규 함수 resolve_path ()
   목적 : 경로를 마지막 이름과 그 이름을 담는 부모 디렉터리로 나눔
   입력 : path - 절대 경로 ('/' 로 시작) 또는 cwd 기준 상대 경로
          last - 마지막 이름을 받을 NAME_MAX + 1 바이트 버퍼
   출력 : 성공하면 열린 부모 디렉터리 (호출한 쪽이 dir_close), last 에 마지막 이름
          토큰이 하나도 없으면 (예 "/") last 는 "."
          path 가 NULL · 빈 문자열이거나 중간 이름이 없거나 디렉터리가 아니거나
          이름이 NAME_MAX 를 넘으면 연 것을 모두 닫고 NULL
   참고 : 조교 슬라이드 6 · 12 - 13, Pintos manual 5.3.3
   주의 : 경로 사본은 malloc 으로 잡아 반환 전에 free, 큰 지역 배열을 두지 않음
          연속된 '/' 로 생기는 빈 토큰은 strtok_r 이 건너뜀
          Cwd 가 NULL 이면 루트를 cwd 로 봄 */
static struct dir *
resolve_path (const char *path, char last[NAME_MAX + 1])
{
  struct thread *cur = thread_current ();
  struct dir *dir = NULL;
  struct inode *inode = NULL;
  char *Copy, *token, *next, *save_ptr;
  size_t len;

  if (path == NULL || path[0] == '\0')
    return NULL;

  len = strlen (path) + 1;
  Copy = malloc (len);
  if (Copy == NULL)
    return NULL;
  strlcpy (Copy, path, len);

  if (path[0] == '/' || cur->Cwd == NULL)
    dir = dir_open_root ();
  else
    dir = dir_reopen (cur->Cwd);
  if (dir == NULL)
    goto fail;

  token = strtok_r (Copy, "/", &save_ptr);
  if (token == NULL)
    {
      strlcpy (last, ".", NAME_MAX + 1);
      free (Copy);
      return dir;
    }

  while ((next = strtok_r (NULL, "/", &save_ptr)) != NULL)
    {
      if (strlen (token) > NAME_MAX)
        goto fail;
      if (!dir_lookup (dir, token, &inode))
        goto fail;
      if (!inode_is_dir (inode))
        {
          inode_close (inode);
          goto fail;
        }
      dir_close (dir);
      dir = dir_open (inode);
      if (dir == NULL)
        goto fail;
      token = next;
    }

  if (strlen (token) > NAME_MAX)
    goto fail;
  strlcpy (last, token, NAME_MAX + 1);
  free (Copy);
  return dir;

 fail:
  dir_close (dir);
  free (Copy);
  return NULL;
}

/* [4-2-1] 신규 함수 discard_inode ()
   목적 : 만들었지만 디렉터리에 연결하지 못한 inode 를 되돌림
   입력 : sector - inode_create () 가 성공한 inode 섹터
   출력 : 없음 (inode 섹터와 데이터 · 인덱스 블록이 모두 해제됨)
   참고 : 조교 슬라이드 6 · 12 - 13, Pintos manual 5.3.3
   주의 : inode_open → inode_remove → inode_close 순서로 마지막 close 의 해제 경로를 탐
          inode_open 이 실패하면 아무것도 하지 않음 */
static void
discard_inode (block_sector_t sector)
{
  struct inode *inode = inode_open (sector);

  if (inode != NULL)
    {
      inode_remove (inode);
      inode_close (inode);
    }
}

/* Initializes the file system module.
   If FORMAT is true, reformats the file system. */
void
filesys_init (bool format) 
{
  fs_device = block_get_role (BLOCK_FILESYS);
  if (fs_device == NULL)
    PANIC ("No file system device found, can't initialize file system.");

  /* [4-4-1] 수정 이력
     변경 내용 : fs_device 를 얻고 검사한 직후, inode_init () 앞에 buffer_cache_init () 호출
     변경 이유 : 포맷과 free map 열기를 포함한 모든 inode 입출력이 cache 를 거치므로 그 전에 초기화해야 함
     영향 범위 : 파일 시스템 초기화 */
  buffer_cache_init ();
  inode_init ();
  free_map_init ();

  if (format) 
    do_format ();

  free_map_open ();
}

/* Shuts down the file system module, writing any unwritten data
   to disk. */
void
filesys_done (void) 
{
  free_map_close ();
  /* [4-4-1] 수정 이력
     변경 내용 : free_map_close () 다음에 buffer_cache_terminate () 로 dirty 칸을 모두 디스크에 기록
     변경 이유 : write-behind 로 cache 에만 있는 내용을 종료 전에 디스크에 남겨야 함 (persistence)
     영향 범위 : shutdown_power_off () 의 filesys_done () 경로 */
  buffer_cache_terminate ();
}

/* Creates a file named NAME with the given INITIAL_SIZE.
   Returns true if successful, false otherwise.
   Fails if a file named NAME already exists,
   or if internal memory allocation fails. */
bool
filesys_create (const char *name, off_t initial_size) 
{
  /* [4-2-1] 수정 이력
     변경 내용 : dir_open_root () 대신 resolve_path () 로 부모 디렉터리와 마지막 이름 Last 를 얻음
                 inode_create () 에 is_dir = false 를 넘기고, 그 뒤 dir_add () 가 실패하면 discard_inode () 로 되돌림
                 inode_create () 전 단계에서 실패하면 원래처럼 free_map_release () 로 섹터만 돌려줌
     변경 이유 : 하위 디렉터리와 상대 · 절대 경로를 지원하고
                 [4-1-1] 이후 inode_create () 가 데이터 블록을 따로 잡으므로 섹터 하나 해제로는 모자람
     영향 범위 : create 시스템 콜 */
  block_sector_t inode_sector = 0;
  char Last[NAME_MAX + 1];
  struct dir *dir = resolve_path (name, Last);
  bool created = false;
  bool success = (dir != NULL
                  && free_map_allocate (1, &inode_sector)
                  && (created = inode_create (inode_sector, initial_size, false))
                  && dir_add (dir, Last, inode_sector));
  if (!success && created)
    discard_inode (inode_sector);
  else if (!success && inode_sector != 0)
    free_map_release (inode_sector, 1);
  dir_close (dir);

  return success;
}

/* Opens the file with the given NAME.
   Returns the new file if successful or a null pointer
   otherwise.
   Fails if no file named NAME exists,
   or if an internal memory allocation fails. */
struct file *
filesys_open (const char *name)
{
  /* [4-2-1] 수정 이력
     변경 내용 : dir_open_root () 대신 resolve_path () 로 부모 디렉터리와 마지막 이름 Last 를 얻어 찾음
     변경 이유 : 하위 디렉터리와 상대 · 절대 경로를 지원, 디렉터리도 같은 방식으로 열림
     영향 범위 : open 시스템 콜, load () 의 실행 파일 열기 */
  char Last[NAME_MAX + 1];
  struct dir *dir = resolve_path (name, Last);
  struct inode *inode = NULL;

  if (dir != NULL)
    dir_lookup (dir, Last, &inode);
  dir_close (dir);

  return file_open (inode);
}

/* Deletes the file named NAME.
   Returns true if successful, false on failure.
   Fails if no file named NAME exists,
   or if an internal memory allocation fails. */
bool
filesys_remove (const char *name) 
{
  /* [4-2-1] 수정 이력
     변경 내용 : dir_open_root () 대신 resolve_path () 를 쓰고, Last 가 "." 또는 ".." 이면 false
     변경 이유 : 하위 디렉터리 경로를 지원하고 "." · ".." 항목과 루트 ("/" 는 Last ".") 삭제를 막음
     영향 범위 : remove 시스템 콜 */
  char Last[NAME_MAX + 1];
  struct dir *dir = resolve_path (name, Last);
  bool success = (dir != NULL
                  && strcmp (Last, ".") && strcmp (Last, "..")
                  && dir_remove (dir, Last));
  dir_close (dir); 

  return success;
}

/* [4-2-1] 신규 함수 filesys_mkdir ()
   목적 : 경로가 가리키는 위치에 새 디렉터리를 만듦
   입력 : path - 만들 디렉터리 경로 (절대 또는 cwd 기준 상대)
   출력 : 성공하면 true, 경로가 잘못되었거나 이름이 이미 있거나 할당이 실패하면 false
   참고 : 조교 슬라이드 6 · 12 - 13, Pintos manual 5.3.3
   주의 : 새 디렉터리에 "." (자기 섹터) 와 ".." (부모 inode 섹터) 를 먼저 넣고 닫은 뒤 부모에 연결함
          실패하면 새 디렉터리를 열어 두었으면 먼저 닫고, dir_create () 가 성공했으면 discard_inode (),
          아니면 섹터가 0 이 아니면 free_map_release (), 부모는 항상 닫음 */
bool
filesys_mkdir (const char *path)
{
  char Last[NAME_MAX + 1];
  block_sector_t sector = 0;
  struct dir *parent = resolve_path (path, Last);
  struct dir *new_dir = NULL;
  bool created = false;
  bool success = false;

  if (parent == NULL)
    return false;
  if (!free_map_allocate (1, &sector))
    goto done;
  created = dir_create (sector, 16);
  if (!created)
    goto done;
  new_dir = dir_open (inode_open (sector));
  if (new_dir == NULL)
    goto done;
  if (!dir_add (new_dir, ".", sector)
      || !dir_add (new_dir, "..", inode_get_inumber (dir_get_inode (parent))))
    goto done;
  dir_close (new_dir);
  new_dir = NULL;
  success = dir_add (parent, Last, sector);

 done:
  if (!success)
    {
      dir_close (new_dir);
      if (created)
        discard_inode (sector);
      else if (sector != 0)
        free_map_release (sector, 1);
    }
  dir_close (parent);
  return success;
}

/* [4-2-1] 신규 함수 filesys_chdir ()
   목적 : 현재 스레드의 작업 디렉터리 (Cwd) 를 바꿈
   입력 : path - 새 작업 디렉터리 경로 (절대 또는 cwd 기준 상대)
   출력 : 성공하면 true, 없거나 디렉터리가 아니거나 열기에 실패하면 false (Cwd 그대로)
   참고 : 조교 슬라이드 6 · 12 - 13, Pintos manual 5.3.3
   주의 : 새 dir 을 연 뒤에만 기존 Cwd 를 닫으므로 실패해도 Cwd 가 사라지지 않음
          Cwd 가 NULL (루트) 이면 dir_close () 가 아무것도 하지 않음 */
bool
filesys_chdir (const char *path)
{
  char Last[NAME_MAX + 1];
  struct dir *dir = resolve_path (path, Last);
  struct inode *inode = NULL;
  struct dir *new_dir;
  struct thread *cur = thread_current ();

  if (dir == NULL)
    return false;
  dir_lookup (dir, Last, &inode);
  dir_close (dir);
  if (inode == NULL || !inode_is_dir (inode))
    {
      inode_close (inode);
      return false;
    }
  new_dir = dir_open (inode);
  if (new_dir == NULL)
    return false;
  dir_close (cur->Cwd);
  cur->Cwd = new_dir;
  return true;
}

/* Formats the file system. */
static void
do_format (void)
{
  /* [4-2-1] 수정 이력
     변경 내용 : 루트를 만든 뒤 열어 "." · ".." 항목을 모두 ROOT_DIR_SECTOR 로 추가하고 닫음
     변경 이유 : 경로 해석이 "." · ".." 를 일반 항목처럼 찾으므로 루트에도 두 항목이 필요함
     영향 범위 : 포맷 직후의 루트 디렉터리 */
  struct dir *root;

  printf ("Formatting file system...");
  free_map_create ();
  if (!dir_create (ROOT_DIR_SECTOR, 16))
    PANIC ("root directory creation failed");
  root = dir_open_root ();
  if (root == NULL
      || !dir_add (root, ".", ROOT_DIR_SECTOR)
      || !dir_add (root, "..", ROOT_DIR_SECTOR))
    PANIC ("root directory creation failed");
  dir_close (root);
  free_map_close ();
  printf ("done.\n");
}
