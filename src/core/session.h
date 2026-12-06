/* =====================================================================
 * ScreenTime —— 会话计时核心（src/core：无平台依赖）
 *
 * 这一层不许 include <windows.h>、不许碰 AWTK：只有时间数学和状态机。
 * 平台层（main.c / ui_awtk.c / hooks.c）负责观测 now、锁屏状态、媒体状态，
 * 然后把本层返回的 action 位变成日志、提示音、LockBegin 等副作用。
 *
 * 为什么抽出来：这套判定（观影模式 / 空闲暂停 / 提前解锁扣时 / warn / 锁屏）
 * 是全程序最容易改错、又最难人工验证的部分，必须能在三个平台上跑断言测试。
 * ===================================================================== */
#ifndef ST_CORE_SESSION_H
#define ST_CORE_SESSION_H

#include <stdint.h>

/* SessionTick 每 1 秒被调一次，每次按 1 秒推进计时（与实现一致，测试也按这个假设）。 */
#define ST_TICK_MS 1000

/* 配置快照：从 Config 里挑出与计时有关的项（core 不知道 Config 长什么样） */
typedef struct {
  int session_minutes;      /* 一次会话允许用多久 */
  int break_minutes;        /* 到点后锁屏休息多久 */
  int warn_minutes;         /* 剩余多少分钟时提醒（0=不提醒） */
  int idle_seconds;         /* 多久没输入算空闲 */
  int idle_pause;           /* 空闲时是否暂停计时 */
  int idle_reset;           /* 空闲结束后：1=重新计一整段，0=接着剩余时间继续 */
  int video_detect;         /* 0=关闭，1=全屏+视频信号，2=只看全屏 */
  int video_quiet_seconds;  /* 观影判定要求的"安静"秒数 */
} StSessCfg;

/* 一次 tick 的外部观测（由平台层填） */
typedef struct {
  int64_t nowMs;            /* 单调时钟毫秒 */
  int     locked;           /* 当前在锁屏 */
  int     fullscreen;       /* 有全屏窗口 */
  int     videoSignals;     /* 检测到视频播放信号 */
  int     videoActive;      /* 正在放视频（窗口化时算"有活动"） */
} StSessObs;

/* 会话状态。写这些字段的平台层代码现在仍用 Interlocked*（保持调用点不变），
   所以时间字段用 int64_t（= Windows LONGLONG）、开关字段用 long（= Windows LONG），
   否则 InterlockedExchange(long*) 会报指针类型不兼容。
   字段带 volatile 与原实现一致（原来是 volatile LONGLONG 全局）。 */
typedef struct {
  volatile int64_t sessionLenMs;    /* 本次会话允许时长 */
  volatile int64_t usageMs;         /* 已使用 */
  volatile int64_t lastInputMs;     /* 最近一次输入（键盘/鼠标/窗口化视频活动） */
  volatile int64_t sessionStartMs;  /* 本次会话开始时刻 */
  volatile long    cinemaMode;      /* 1=观影模式：暂停计时且不锁屏 */
  volatile long    idleLogged;      /* 已经打过"空闲暂停"那行日志 */
  volatile long    warned;          /* 本次会话已经提醒过 */
} StSess;

/* StSessTick 的返回值：本 tick 决定要发生的副作用，由调用方去执行 */
enum {
  ST_ACT_NONE          = 0,
  ST_ACT_CINEMA_ENTER  = 1 << 0,
  ST_ACT_CINEMA_EXIT   = 1 << 1,
  ST_ACT_IDLE_ENTER    = 1 << 2,   /* 刚进入空闲：只报一次 */
  ST_ACT_IDLE_RESUME   = 1 << 3,   /* 空闲结束，接着剩余时间继续 */
  ST_ACT_IDLE_NEWSESS  = 1 << 4,   /* 空闲结束且 idle_reset：core 已重置，调用方只需记日志 */
  ST_ACT_LOCK          = 1 << 5,   /* 到点，该锁屏休息 */
  ST_ACT_WARN          = 1 << 6,   /* 进入 warn 窗口，该提醒一次 */
  ST_ACT_LOCKED_IGNORE = 1 << 7    /* 锁屏中：本 tick 什么都不做 */
};

/* 开一段新会话：所有字段清零，不会读到未初始化内存（单测里直接声明结构体也安全）。 */
void StSessInit(StSess* s, int64_t nowMs, int64_t sessionLenMs);

/* 推进一秒，返回要执行的副作用 */
uint32_t StSessTick(StSess* s, const StSessCfg* cfg, const StSessObs* obs);

int64_t StSessRemainMs(const StSess* s);

#endif /* ST_CORE_SESSION_H */
