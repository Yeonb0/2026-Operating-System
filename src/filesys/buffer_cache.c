/* [4-4-1] 신규 파일 buffer_cache.c
   목적 : 64 칸 buffer cache 구현, clock 교체와 write-behind
   입력 : inode.c 의 섹터 읽기 · 쓰기 요청
   출력 : cache 에서 읽은 섹터 데이터, 교체 · 종료 때 디스크에 기록되는 dirty 칸
   참고 : 조교 슬라이드 19 - 30, Pintos manual 5.3.4
   주의 : cache 배열과 clock_hand 는 buffer_cache_lock 으로 보호
          lock 순서는 Filesys_lock → buffer_cache_lock, 이 파일 안에서 Filesys_lock 을 잡지 않음
          block_read · block_write 는 lock 을 쥔 채 잠들 수 있음
          dirty 칸은 교체될 때와 buffer_cache_terminate () 때만 디스크에 씀 (write-behind) */
#include "filesys/buffer_cache.h"
#include <debug.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include "filesys/filesys.h"
#include "threads/synch.h"

/* [4-4-1] 신규 구조체 buffer_cache_entry
   목적 : cache 한 칸의 상태 비트와 섹터 데이터
   입력 : 없음
   출력 : 없음
   참고 : 조교 슬라이드 29, Pintos manual 5.3.4
   주의 : valid_bit - 칸에 섹터가 들어 있음
          reference_bit - 최근 접근, clock 이 한 번 봐 줌
          dirty_bit - 디스크보다 새 내용, 내보낼 때 기록해야 함
          필드 이름은 슬라이드를 따름 */
struct buffer_cache_entry
  {
    bool valid_bit;
    bool reference_bit;
    bool dirty_bit;
    block_sector_t disk_sector;
    uint8_t buffer[BLOCK_SECTOR_SIZE];
  };

/* [4-4-1] 신규 상수 NUM_CACHE
   목적 : cache 칸 수
   입력 : 없음
   출력 : 64
   참고 : 조교 슬라이드 29, Pintos manual 5.3.4 (64 섹터 이하)
   주의 : 64 칸 x 약 520 바이트라 static 배열로 둠 */
#define NUM_CACHE 64

/* [4-4-1] 신규 전역 cache · buffer_cache_lock · clock_hand
   목적 : cache 칸 배열, 그 보호 lock, clock 교체 바늘
   입력 : 없음
   출력 : 없음
   참고 : 조교 슬라이드 29, Pintos manual 5.3.4
   주의 : 이름은 슬라이드를 따름 (배열 첫 글자 대문자 규칙보다 슬라이드 우선)
          clock_hand 는 다음에 살펴볼 칸 번호 */
static struct buffer_cache_entry cache[NUM_CACHE];
static struct lock buffer_cache_lock;
static size_t clock_hand;

/* [4-4-1] 신규 함수 buffer_cache_init ()
   목적 : 모든 칸을 비우고 lock 과 clock 바늘을 초기화
   입력 : 없음
   출력 : 없음
   참고 : 조교 슬라이드 30, Pintos manual 5.3.4
   주의 : filesys_init () 에서 inode_init () 보다 먼저 부름 */
void
buffer_cache_init (void)
{
  size_t i;

  for (i = 0; i < NUM_CACHE; i++)
    {
      cache[i].valid_bit = false;
      cache[i].reference_bit = false;
      cache[i].dirty_bit = false;
    }
  clock_hand = 0;
  lock_init (&buffer_cache_lock);
}

/* [4-4-1] 신규 함수 buffer_cache_terminate ()
   목적 : 종료 때 dirty 칸을 모두 디스크에 기록
   입력 : 없음
   출력 : 없음
   참고 : 조교 슬라이드 30, Pintos manual 5.3.4
   주의 : filesys_done () 에서 free_map_close () 다음에 부름 */
void
buffer_cache_terminate (void)
{
  buffer_cache_flush_all ();
}

/* [4-4-1] 신규 함수 buffer_cache_lookup ()
   목적 : sector 를 담고 있는 칸을 찾음
   입력 : sector - 찾을 디스크 섹터 번호
   출력 : valid_bit 이고 disk_sector 가 sector 인 칸, 없으면 NULL
   참고 : 조교 슬라이드 30, Pintos manual 5.3.4
   주의 : 선형 탐색, buffer_cache_lock 을 쥔 상태에서만 부름 */
struct buffer_cache_entry *
buffer_cache_lookup (block_sector_t sector)
{
  size_t i;

  ASSERT (lock_held_by_current_thread (&buffer_cache_lock));

  for (i = 0; i < NUM_CACHE; i++)
    if (cache[i].valid_bit && cache[i].disk_sector == sector)
      return &cache[i];
  return NULL;
}

/* [4-4-1] 신규 함수 buffer_cache_select_victim ()
   목적 : clock 알고리즘으로 새 섹터를 담을 칸을 고름
   입력 : 없음
   출력 : 비어 있는 (valid_bit 이 false 인) 칸
   참고 : 조교 슬라이드 25 - 30, Pintos manual 5.3.4
   주의 : clock_hand 칸부터 돌며 빈 칸이면 그대로, reference_bit 이 true 면 false 로 내리고 다음 칸,
          false 면 flush_entry 로 기록한 뒤 valid_bit 를 false 로 하고 반환
          반환할 때 clock_hand 는 반환한 칸의 다음 칸
          한 바퀴 안에 모든 reference_bit 이 내려가므로 두 바퀴 안에 끝남
          buffer_cache_lock 을 쥔 상태에서만 부름 */
struct buffer_cache_entry *
buffer_cache_select_victim (void)
{
  struct buffer_cache_entry *e;

  ASSERT (lock_held_by_current_thread (&buffer_cache_lock));

  for (;;)
    {
      e = &cache[clock_hand];
      clock_hand = (clock_hand + 1) % NUM_CACHE;

      if (!e->valid_bit)
        return e;
      if (e->reference_bit)
        {
          e->reference_bit = false;
          continue;
        }
      buffer_cache_flush_entry (e);
      e->valid_bit = false;
      return e;
    }
}

/* [4-4-1] 신규 함수 buffer_cache_flush_entry ()
   목적 : 칸 하나가 dirty 이면 디스크에 기록
   입력 : entry - 기록할 칸
   출력 : 없음 (기록하면 dirty_bit 이 false)
   참고 : 조교 슬라이드 30, Pintos manual 5.3.4
   주의 : valid_bit 이고 dirty_bit 인 칸만 block_write 함
          buffer_cache_lock 을 쥔 상태에서만 부름 */
void
buffer_cache_flush_entry (struct buffer_cache_entry *entry)
{
  ASSERT (lock_held_by_current_thread (&buffer_cache_lock));

  if (entry->valid_bit && entry->dirty_bit)
    {
      block_write (fs_device, entry->disk_sector, entry->buffer);
      entry->dirty_bit = false;
    }
}

/* [4-4-1] 신규 함수 buffer_cache_flush_all ()
   목적 : 모든 dirty 칸을 디스크에 기록
   입력 : 없음
   출력 : 없음
   참고 : 조교 슬라이드 30, Pintos manual 5.3.4
   주의 : buffer_cache_lock 을 직접 잡고 놓음 */
void
buffer_cache_flush_all (void)
{
  size_t i;

  lock_acquire (&buffer_cache_lock);
  for (i = 0; i < NUM_CACHE; i++)
    buffer_cache_flush_entry (&cache[i]);
  lock_release (&buffer_cache_lock);
}

/* [4-4-1] 신규 함수 buffer_cache_read ()
   목적 : 섹터 하나를 cache 를 거쳐 읽음
   입력 : sector - 읽을 디스크 섹터 번호
          buffer - 결과를 받을 BLOCK_SECTOR_SIZE 바이트 버퍼
   출력 : buffer 에 섹터 내용
   참고 : 조교 슬라이드 30, Pintos manual 5.3.4
   주의 : cache 에 없으면 victim 칸에 block_read 로 채움
          읽은 칸은 reference_bit 을 true 로 함 */
void
buffer_cache_read (block_sector_t sector, void *buffer)
{
  struct buffer_cache_entry *e;

  lock_acquire (&buffer_cache_lock);
  e = buffer_cache_lookup (sector);
  if (e == NULL)
    {
      e = buffer_cache_select_victim ();
      block_read (fs_device, sector, e->buffer);
      e->disk_sector = sector;
      e->valid_bit = true;
      e->dirty_bit = false;
    }
  memcpy (buffer, e->buffer, BLOCK_SECTOR_SIZE);
  e->reference_bit = true;
  lock_release (&buffer_cache_lock);
}

/* [4-4-1] 신규 함수 buffer_cache_write ()
   목적 : 섹터 하나 전체를 cache 에 씀 (디스크 기록은 나중에)
   입력 : sector - 쓸 디스크 섹터 번호
          buffer - 쓸 BLOCK_SECTOR_SIZE 바이트 버퍼
   출력 : 없음 (칸이 dirty 가 됨)
   참고 : 조교 슬라이드 30, Pintos manual 5.3.4
   주의 : 섹터 전체를 덮으므로 cache 에 없어도 디스크에서 읽지 않음
          쓴 칸은 dirty_bit · reference_bit 을 true 로 함 */
void
buffer_cache_write (block_sector_t sector, const void *buffer)
{
  struct buffer_cache_entry *e;

  lock_acquire (&buffer_cache_lock);
  e = buffer_cache_lookup (sector);
  if (e == NULL)
    {
      e = buffer_cache_select_victim ();
      e->disk_sector = sector;
      e->valid_bit = true;
    }
  memcpy (e->buffer, buffer, BLOCK_SECTOR_SIZE);
  e->dirty_bit = true;
  e->reference_bit = true;
  lock_release (&buffer_cache_lock);
}
