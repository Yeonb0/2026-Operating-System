/* [4-4-1] 신규 파일 buffer_cache.h
   목적 : 파일 시스템 디스크 섹터를 메모리에 64 칸 담아 두는 buffer cache 의 인터페이스
   입력 : 없음
   출력 : buffer_cache_entry 선언과 cache 함수 원형
   참고 : 조교 슬라이드 19 - 30 (구조체 29, 함수 구성 30), Pintos manual 5.3.4
   주의 : 구조체 정의는 buffer_cache.c 에만 둠
          read · write 는 섹터 하나 전체 (BLOCK_SECTOR_SIZE 바이트) 단위
          lookup · select_victim · flush_entry 는 buffer_cache_lock 을 쥔 상태에서만 부름 */
#ifndef FILESYS_BUFFER_CACHE_H
#define FILESYS_BUFFER_CACHE_H

#include "devices/block.h"

/* [4-4-1] 신규 구조체 선언 buffer_cache_entry
   목적 : cache 한 칸 (섹터 하나) 의 상태와 데이터
   입력 : 없음
   출력 : 없음
   참고 : 조교 슬라이드 29, Pintos manual 5.3.4
   주의 : 정의는 buffer_cache.c */
struct buffer_cache_entry;

/* [4-4-1] 신규 함수 원형
   목적 : cache 초기화 · 종료, 섹터 읽기 · 쓰기, 칸 찾기 · 교체 · 기록
   입력 : sector - 디스크 섹터 번호, buffer - BLOCK_SECTOR_SIZE 바이트 버퍼, entry - cache 칸
   출력 : lookup · select_victim 은 cache 칸 (lookup 은 없으면 NULL)
   참고 : 조교 슬라이드 30, Pintos manual 5.3.4
   주의 : 구현은 buffer_cache.c */
void buffer_cache_init (void);
void buffer_cache_terminate (void);
void buffer_cache_read (block_sector_t sector, void *buffer);
void buffer_cache_write (block_sector_t sector, const void *buffer);
struct buffer_cache_entry *buffer_cache_lookup (block_sector_t);
struct buffer_cache_entry *buffer_cache_select_victim (void);
void buffer_cache_flush_entry (struct buffer_cache_entry *);
void buffer_cache_flush_all (void);

#endif /* filesys/buffer_cache.h */
