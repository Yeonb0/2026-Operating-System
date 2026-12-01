#ifndef THREADS_THREAD_H
#define THREADS_THREAD_H

#include <debug.h>
#include <list.h>
#include <stdint.h>

/* [1-1-7] exec, wait : 부모-자식 동기화에 세마포어를 사용하기 위해 포함
   참고 : threads/synch.h
   주의 : synch.h 는 thread.h 를 포함하지 않으므로 순환 참조가 생기지 않는다
          struct lock 안의 struct thread * 는 불완전 타입으로도 문제가 없다 */
#include "threads/synch.h"
#include <stdbool.h>

/* [1-2-1] File Descriptor : 파일 디스크립터 테이블 크기 계산에 PGSIZE 를 쓰기 위해 포함
   참고 : threads/vaddr.h 의 #define PGSIZE (1 << PGBITS)
   주의 : vaddr.h 가 포함하는 것은 debug.h, stdint.h, stdbool.h, loader.h 뿐이라
          thread.h 를 되부르지 않는다, 즉 순환 참조가 생기지 않는다 */
#include "threads/vaddr.h"
/* [3-1-2] Supplemental Page Table : hash.h 포함
   변경 내용 : VM 빌드에서 struct thread 의 Spt 필드를 위해 hash.h 를 include 한다
   변경 이유 : 프로세스별 보조 페이지 테이블을 hash 로 관리하기 위해 (매뉴얼 4.1.4)
   영향 범위 : VM 빌드의 thread.h 만, 다른 빌드는 변화 없음 */
#ifdef VM
#include <hash.h>
#endif

/* [2-2-4] Priority Aging : aging 사용 여부 플래그 선언
   목적 : 커널 옵션 -aging 이 주어졌는지 다른 파일에서 확인할 수 있게 한다
   참고 : 조교 슬라이드 30 - 31
   주의 : -aging 커널 옵션이 있을 때만 true, userprog 빌드에서는 선언되지 않는다 */
#ifndef USERPROG
/* Project #3. */
extern bool thread_prior_aging;
#endif

/* States in a thread's life cycle. */
enum thread_status
  {
    THREAD_RUNNING,     /* Running thread. */
    THREAD_READY,       /* Not running but ready to run. */
    THREAD_BLOCKED,     /* Waiting for an event to trigger. */
    THREAD_DYING        /* About to be destroyed. */
  };

/* Thread identifier type.
   You can redefine this to whatever type you like. */
typedef int tid_t;
#define TID_ERROR ((tid_t) -1)          /* Error value for tid_t. */

/* Thread priorities. */
#define PRI_MIN 0                       /* Lowest priority. */
#define PRI_DEFAULT 31                  /* Default priority. */
#define PRI_MAX 63                      /* Highest priority. */

/* [1-2-1] File Descriptor : 파일 디스크립터 번호 규약
   목적 : 표준 입출력이 선점한 0, 1 과 실제 파일이 쓸 번호 범위를 한곳에 모은다
   입력 : 없음
   출력 : 없음
   참고 : proj1 슬라이드 69 - STDIN = 0, STDOUT = 1 이며
          Pintos 에서는 각 스레드가 독립적인 파일 디스크립터를 관리한다
          Pintos manual 3.3.4 open - fd 0 과 1 은 콘솔 예약이라
          사용자 파일에는 절대 배정되지 않는다
   주의 : FD_MAX 는 테이블 한 페이지에 들어가는 항목 수와 같다
          sizeof 결과는 부호 없는 정수이므로 int 로 캐스팅해 두지 않으면
          int fd 와 비교할 때 -W 옵션의 부호 비교 경고가 발생한다
          struct file 은 여기서 불완전 타입이지만 포인터의 크기는 확정되므로
          filesys/file.h 를 포함할 필요가 없다 */
#define FD_BASE 2                       /* First fd usable by real files */
#define FD_MAX ((int) (PGSIZE / sizeof (struct file *)))

/* A kernel thread or user process.

   Each thread structure is stored in its own 4 kB page.  The
   thread structure itself sits at the very bottom of the page
   (at offset 0).  The rest of the page is reserved for the
   thread's kernel stack, which grows downward from the top of
   the page (at offset 4 kB).  Here's an illustration:

        4 kB +---------------------------------+
             |          kernel stack           |
             |                |                |
             |                |                |
             |                V                |
             |         grows downward          |
             |                                 |
             |                                 |
             |                                 |
             |                                 |
             |                                 |
             |                                 |
             |                                 |
             |                                 |
             +---------------------------------+
             |              magic              |
             |                :                |
             |                :                |
             |               name              |
             |              status             |
        0 kB +---------------------------------+

   The upshot of this is twofold:

      1. First, `struct thread' must not be allowed to grow too
         big.  If it does, then there will not be enough room for
         the kernel stack.  Our base `struct thread' is only a
         few bytes in size.  It probably should stay well under 1
         kB.

      2. Second, kernel stacks must not be allowed to grow too
         large.  If a stack overflows, it will corrupt the thread
         state.  Thus, kernel functions should not allocate large
         structures or arrays as non-static local variables.  Use
         dynamic allocation with malloc() or palloc_get_page()
         instead.

   The first symptom of either of these problems will probably be
   an assertion failure in thread_current(), which checks that
   the `magic' member of the running thread's `struct thread' is
   set to THREAD_MAGIC.  Stack overflow will normally change this
   value, triggering the assertion. */
/* The `elem' member has a dual purpose.  It can be an element in
   the run queue (thread.c), or it can be an element in a
   semaphore wait list (synch.c).  It can be used these two ways
   only because they are mutually exclusive: only a thread in the
   ready state is on the run queue, whereas only a thread in the
   blocked state is on a semaphore wait list. */
struct thread
  {
    /* Owned by thread.c. */
    tid_t tid;                          /* Thread identifier. */
    enum thread_status status;          /* Thread state. */
    char name[16];                      /* Name (for debugging purposes). */
    uint8_t *stack;                     /* Saved stack pointer. */
    int priority;                       /* Priority. */
    struct list_elem allelem;           /* List element for all threads list. */

    /* Shared between thread.c and synch.c. */
    struct list_elem elem;              /* List element. */

    /* [2-1-2] Alarm Clock : 깨어날 절대 tick 저장
       목적 : timer_sleep () 이 busy waiting 없이 스레드를 재우기 위한 필드
       참고 : Pintos manual 2.2.2, 조교 슬라이드 24
       주의 : elem 은 BLOCKED 상태에서 Sleep_list 에도 쓰인다
              조건부 컴파일 밖에 둔다 */
    int64_t wakeup_tick;                /* Tick at which to wake up. */

    /* [2-3-2] BSD Scheduler : 스레드별 nice 와 recent_cpu
       목적 : 우선순위 공식 PRI_MAX - (recent_cpu / 4) - (nice * 2) 에 쓸 값을 저장한다
       참고 : 조교 슬라이드 36 - 38, Pintos manual B.1 - B.3
       주의 : nice 는 -20 ~ 20 정수, recent_cpu 는 17.14 고정소수점 값이다,
              처음 만든 스레드는 0, 그 밖에는 부모 값을 물려받는다,
              조건부 컴파일 밖에 둔다 */
    int nice;
    int recent_cpu;

#ifdef USERPROG
    /* Owned by userprog/process.c. */
    uint32_t *pagedir;                  /* Page directory. */

    /* [1-1-5] Process Termination Message : 종료 상태 저장
       목적 : exit() 이 넘긴 종료 상태를 process_exit() 이 출력할 때까지 보관한다
       참고 : Pintos manual 3.3.2, proj1 슬라이드 31 - 32
              슬라이드 32 가 "프로세스 이름은 struct thread 를 참고하라" 고 안내하며,
              종료 상태도 같은 구조체에 두는 것이 자연스럽다
       주의 : 초기값은 start_process() 에서 -1 로 설정한다
              page fault 등으로 강제 종료되는 경로는 exit() 을 거치지 않는데,
              그때 기대되는 종료 코드가 -1 이기 때문이다
              1-1-7 의 wait 구현에서 부모가 이 값을 읽어 간다 */
    int exit_status;                    /* Exit status for termination message. */

    /* [1-1-7] exec, wait : 부모-자식 프로세스 관리
       목적 : 부모가 자식의 적재 결과와 종료 상태를 기다릴 수 있게 한다
       참고 : Pintos manual 3.3.4 exec / wait, proj1 슬라이드 44
       주의 : Load_sema  - 부모가 process_execute() 에서 자식의 load 완료를 기다린다
              Exit_sema  - 부모가 process_wait() 에서 자식의 종료를 기다린다
              Destroy_sema - 자식이 부모에게 종료 상태를 넘겨줄 때까지
                             자신의 struct thread 가 해제되지 않도록 붙잡는다
              세 개를 분리한 이유는 각각 기다리는 주체와 시점이 다르기 때문이다
              이 구조는 Prj1-2 와 Project 2 에서 그대로 재사용된다 */
    struct thread *Parent;              /* Parent process. */
    struct list Child_list;             /* List of child processes. */
    struct list_elem Child_elem;        /* Element in parent's Child_list. */
    bool is_loaded;                     /* True if executable loaded. */
    struct semaphore Load_sema;         /* Signals load completion. */
    struct semaphore Exit_sema;         /* Signals process exit. */
    struct semaphore Destroy_sema;      /* Waits until parent reaps status. */

    /* [1-2-1] File Descriptor : 프로세스별 파일 디스크립터 테이블
       목적 : 사용자 프로그램이 open 으로 받은 fd 번호를 struct file * 로 되돌린다
       참고 : proj1 슬라이드 69 - 각 스레드가 독립적인 파일 디스크립터를 관리한다
              proj1 슬라이드 71 - 파일 조작은 filesys/file.h 의 API 를 사용한다
              Pintos manual 3.3.4 open
       주의 : 배열 실체는 start_process() 에서 palloc_get_page (PAL_ZERO) 로 잡고
              process_exit() 에서 열린 파일을 모두 닫은 뒤 해제한다
              구조체 안에 배열을 직접 두지 않는 이유는 이 파일 위쪽 원문 주석이
              struct thread 를 1 kB 아래로 유지하라고 못박기 때문이다
              커널 스레드는 이 테이블을 쓰지 않으므로 NULL 로 남는다
              0 번과 1 번 칸은 표준 입출력 몫이라 항상 NULL 이다
              같은 파일을 두 번 열면 서로 다른 칸에 서로 다른 struct file * 이
              들어가야 open-twice 가 통과한다
              별도의 다음 번호 카운터는 두지 않는다
              카운터만 올리면 close 로 비운 칸을 재사용하지 못해 fd 가 고갈되므로,
              open 에서 FD_BASE 부터 빈 칸을 찾는 방식으로 1-2-3 에서 구현한다 */
    struct file **Fd_table;             /* Per-process file descriptor table */

    /* [1-2-6] Denying Writes to Executables : 실행 중인 파일 보관
       목적 : 이 프로세스가 실행 중인 파일을 열어 둔 채로 붙잡아
              끝날 때까지 아무도 덮어쓰지 못하게 한다
       참고 : proj1 슬라이드 72 - Denying Writes to Executable files
              Pintos manual 3.3.5 - file_deny_write (), file_allow_write ()
       주의 : load () 에서 file_deny_write () 를 부른 뒤 여기에 보관하고,
              process_exit () 에서 file_close () 로 닫는다
              file_close () 가 내부에서 file_allow_write () 를 부르므로
              허용 처리를 따로 하지 않는다
              쓰기 금지는 inode 단위라, 다른 프로세스가 같은 파일을 새로 열어
              얻은 fd 로 써도 0 바이트만 기록된다
              적재에 실패한 경우 load () 안에서 닫고 이 필드는 NULL 로 남긴다 */
    struct file *Exec_file;             /* Executable file, write denied */

    /* [4-2-1] 신규 필드 Cwd
       목적 : 프로세스의 현재 작업 디렉터리, 상대 경로 해석의 시작점
       입력 : start_process () 에서 부모 Cwd 를 dir_reopen 으로 물려받고 chdir 로 바뀜
       출력 : filesys.c 의 resolve_path () · filesys_chdir () 가 읽음
       참고 : 조교 슬라이드 6 · 12 - 13, Pintos manual 5.3.3
       주의 : NULL 이면 루트, init_thread () 의 memset 으로 NULL 에서 시작
              process_exit () 에서 Filesys_lock 안에서 닫고 NULL 로 되돌림 */
    struct dir *Cwd;                    /* Current working directory */

    /* [3-1-2] Supplemental Page Table : 프로세스별 SPT 필드
       변경 내용 : VM 빌드에서 struct thread 에 hash Spt 를 추가한다
       변경 이유 : 페이지마다 출처와 속성을 기록하는 보조 페이지 테이블을
                   프로세스별로 두기 위해 (매뉴얼 4.1.4)
       영향 범위 : VM 빌드의 struct thread 크기, 다른 빌드는 변화 없음
       주의 : pagedir 가 NULL 이 아니면 Spt 가 초기화되어 있다 */
#ifdef VM
    struct hash Spt;                    /* Supplemental page table */
    /* [3-3-1] Stack Growth : 시스템 콜 진입 시 사용자 esp 필드
       변경 내용 : VM 빌드에서 struct thread 에 user_esp 를 추가한다
       변경 이유 : 커널 문맥의 fault 에서는 f->esp 가 사용자 esp 가 아니므로
                   syscall_handler () 가 진입 때 저장한 값으로 스택 접근을 판정한다 (매뉴얼 4.3.3)
       영향 범위 : VM 빌드의 struct thread 크기, 다른 빌드는 변화 없음 */
    void *user_esp;                     /* 시스템 콜 진입 시 사용자 esp */
    /* [3-4-1] Memory Mapped Files : 프로세스별 mmap 목록 필드
       변경 내용 : VM 빌드에서 struct thread 에 Mmap_list 와 next_mapid 를 추가한다
       변경 이유 : mmap 으로 만든 매핑을 번호로 찾아 munmap 하고 종료 때 모두 내리기 위해 (매뉴얼 4.3.4)
       영향 범위 : VM 빌드의 struct thread 크기, 다른 빌드는 변화 없음
       주의 : load () 가 pagedir 생성 직후 초기화한다, pagedir 가 NULL 이 아니면 초기화되어 있다 */
    struct list Mmap_list;              /* mmap 매핑 목록 */
    int next_mapid;                     /* 다음에 줄 매핑 번호 */
#endif
#endif

    /* Owned by thread.c. */
    unsigned magic;                     /* Detects stack overflow. */
  };

/* If false (default), use round-robin scheduler.
   If true, use multi-level feedback queue scheduler.
   Controlled by kernel command-line option "-o mlfqs". */
extern bool thread_mlfqs;

void thread_init (void);
void thread_start (void);

void thread_tick (void);
void thread_print_stats (void);

typedef void thread_func (void *aux);
tid_t thread_create (const char *name, int priority, thread_func *, void *);

void thread_block (void);
void thread_unblock (struct thread *);

struct thread *thread_current (void);
tid_t thread_tid (void);
const char *thread_name (void);

void thread_exit (void) NO_RETURN;
void thread_yield (void);

/* [2-1-2] Alarm Clock : 재우기와 깨우기 선언
   참고 : Pintos manual 2.2.2, 조교 슬라이드 24 */
void thread_sleep (int64_t wakeup_tick);
void thread_wake_up (void);

/* [2-2-1] Priority Scheduling : 우선순위 내림차순 비교 함수 선언
   참고 : Pintos manual 2.2.3, 조교 슬라이드 25 - 27 */
bool thread_priority_greater (const struct list_elem *a,
                              const struct list_elem *b, void *aux);

/* [2-2-2] Priority Scheduling : 선점 검사 함수 선언
   참고 : Pintos manual 2.2.3, 조교 슬라이드 26 - 27 */
void thread_check_preempt (void);

/* [2-2-5] Priority Aging : ready_list 스레드 우선순위 올리기 선언
   참고 : 조교 슬라이드 30, 32 */
void thread_aging (void);

/* [2-3-2] BSD Scheduler : 우선순위 계산 함수 선언
   참고 : 조교 슬라이드 37, Pintos manual B.2 */
void thread_calc_priority (struct thread *t);

/* [2-3-3] BSD Scheduler : 매 tick mlfqs 처리 함수 선언
   참고 : 조교 슬라이드 37 - 40 */
void thread_mlfqs_tick (void);

/* Performs some operation on thread t, given auxiliary data AUX. */
typedef void thread_action_func (struct thread *t, void *aux);
void thread_foreach (thread_action_func *, void *);

int thread_get_priority (void);
void thread_set_priority (int);

int thread_get_nice (void);
void thread_set_nice (int);
int thread_get_recent_cpu (void);
int thread_get_load_avg (void);

#endif /* threads/thread.h */