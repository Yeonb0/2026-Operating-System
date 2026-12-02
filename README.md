# Pintos : 한 학기 운영체제 구현

서강대학교 CSE4070 운영체제 (2026 2학기) 개인 프로젝트입니다.
뼈대만 있는 x86 교육용 커널 [Pintos](https://web.stanford.edu/class/cs140/projects/pintos/pintos.html) 위에 사용자 프로그램, 스케줄러, 가상 메모리, 파일 시스템을 네 단계에 걸쳐 직접 구현했습니다.

소개 페이지 : https://yeonbora.dev/projects/pintos/

---

## 결과

| 단계 | 내용 | 결과 |
| --- | --- | --- |
| Project 1 | User Program | `make grade` 100.0% (userprog 80 / 80) |
| Project 2 | Threads (Scheduling) | alarm 6 · priority 6 · mlfqs 9 통과, priority-lifo 15 → 0 순서 확인 |
| Project 3 | Virtual Memory | vm build 113 / 113 통과, userprog build 80 / 80 유지 |
| Project 4 | File System | filesys `make check` 125 / 125, `make grade` 100.0% |

- Project 2 의 threads `make check` 에서 priority donation · condition variable 테스트 (8개) 는 과제 범위 밖이라 구현하지 않았습니다
- 단계마다 앞 단계 빌드 (userprog · vm) 의 테스트를 다시 돌려 회귀가 없는 것을 확인했습니다

---

## 단계별 구현

### Project 1 : User Program (`src/userprog`)
- 명령행을 나눠 사용자 스택에 `argc` / `argv` 를 쌓는 argument passing
- 시스템 콜 인자로 넘어온 사용자 주소 검증
- `halt` · `exit` · `exec` · `wait` · `read` · `write`, 추가 시스템 콜 `fibonacci` · `max_of_four_int`
- 프로세스별 파일 디스크립터 테이블과 `create` · `remove` · `open` · `close` · `filesize` · `seek` · `tell`
- 실행 중인 파일 쓰기 금지, 파일 시스템 접근 동기화

### Project 2 : Threads (`src/threads`, `src/devices/timer.c`)
- busy waiting 없는 alarm clock : 잠든 스레드를 sleep list 에 두고 tick 마다 깨운다
- 우선순위 스케줄링 : 우선순위 순 ready list, 생성 · 우선순위 변경 · 깨어남 · `sema_up` 때 선점
- aging : 대기 중인 스레드의 우선순위를 tick 마다 올려 기아를 막는다 (`-aging` 옵션)
- 4.4BSD 스케줄러 : 17.14 고정소수점으로 `nice` · `recent_cpu` · `load_avg` 계산

### Project 3 : Virtual Memory (`src/vm`)
- frame table 과 프로세스별 보조 페이지 테이블 (hash), 실행 파일 페이지 lazy loading
- swap table (`BLOCK_SWAP` + bitmap) 과 second chance (clock) 교체
- 시스템 콜이 쓰는 페이지와 적재 중인 frame 고정 (pinning)
- `esp - 32` 기준 stack growth (최대 8MB)
- `mmap` / `munmap` : lazy loading, 해제 · 종료 때 dirty 페이지를 파일에 다시 쓴다

### Project 4 : File System (`src/filesys`)
- direct / indirect / doubly indirect 인덱스 블록으로 바꾼 inode 와 파일 확장
- 하위 디렉터리 (`.` · `..`), 프로세스별 현재 디렉터리, 절대 · 상대 경로
- `chdir` · `mkdir` · `readdir` · `isdir` · `inumber`
- 64칸 버퍼 캐시 : clock 교체, write-behind

---

## 어려웠던 점

- **mmap 과 교체가 만나는 교착 상태** : dirty mmap 페이지를 교체할 때 바로 파일에 쓰면 `Frame_lock` 을 쥔 채 `Filesys_lock` 을 기다리게 됩니다. 교체 때는 swap 에 두고, 해제 · 종료 때 파일에 쓰도록 나눠 순서를 끊었습니다
- **커널 문맥의 page fault** : 시스템 콜 안에서 사용자 스택이 자라야 하는 경우를 위해 시스템 콜 진입 때 사용자 `esp` 를 저장해 두고 stack growth 판정에 썼습니다
- **개발 환경** : 채점 서버 (cspro9) 에서 VS Code 사용이 금지되어, 로컬 WSL2 + QEMU 에 같은 환경을 만들어 개발 · 1차 검증을 하고 서버에서 다시 확인하는 이중 구조로 진행했습니다

---

## 빌드와 테스트

로컬 WSL2 (Ubuntu 22.04) + QEMU (`qemu-system-i386`) 에서 개발하고, 학교 서버 cspro9 에서 다시 검증했습니다.

```bash
# src/utils 를 PATH 에 추가
export PATH="$PWD/src/utils:$PATH"

# 단계별 빌드와 테스트 : userprog / threads / vm / filesys
cd src/filesys
make
make check
make grade
```

---

## 기록

- `docs/report-notes.md` : 단계별 구현 이유 · 문제와 해결 · 테스트 결과 (보고서 작성용)
- `docs/verify/` : 단계별 `make check` · `make grade` 결과
- 커밋은 `Prj<단계>-<번호>: <내용>` 형식이고, 커밋 메시지 본문에 그 단계의 확인 결과를 남겼습니다
