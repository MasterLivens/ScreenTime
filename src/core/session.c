/* =====================================================================
 * src/core/session.c —— 会话计时状态机（从 src/main.c 的 SessionTick 抽出）
 *
 * 与旧实现逐条对应，顺序也保持一致，避免"顺手改行为"：
 *   ② 窗口化放视频 → 刷新空闲计时器（否则看窗口化视频会被判空闲而暂停计时）
 *   ① 观影模式（全屏 + 视频信号 + 已经安静一段时间）→ 不计时、不锁屏
 *   空闲暂停 / 空闲结束（继续 or 重新计一整段）
 *   推进 1 秒 → 到点锁屏 → warn 提醒
 * ===================================================================== */
#include "core/session.h"

void StSessInit(StSess* s, int64_t nowMs, int64_t sessionLenMs) {
  s->sessionLenMs   = sessionLenMs;
  s->usageMs        = 0;
  s->lastInputMs    = nowMs;
  s->sessionStartMs = nowMs;
  s->cinemaMode     = 0;
  s->warned         = 0;
  s->idleLogged     = 0;
  /* idleLogged 也清掉：旧实现里它是 main.c 的 static，理论上 SessionReset 不会清；
     但"空闲暂停中"状态不可能同又发生 SessionReset（回到输入就会先清），
     而且不清会让新分配的内存当垃圾值读入。行为等价，结构体更安全。 */
}

int64_t StSessRemainMs(const StSess* s) {
  int64_t r = s->sessionLenMs - s->usageMs;
  return r > 0 ? r : 0;
}

uint32_t StSessTick(StSess* s, const StSessCfg* cfg, const StSessObs* obs) {
  int64_t now = obs->nowMs;
  int64_t idleMs, idlePauseMs, remain;
  int paused, wantCinema;
  uint32_t act = ST_ACT_NONE;

  if (obs->locked) return ST_ACT_LOCKED_IGNORE;

  /* ② 窗口化视频播放算"有活动" */
  if (cfg->video_detect != 0 && !obs->fullscreen && obs->videoActive)
    s->lastInputMs = now;

  /* ① 观影模式 */
  {
    int fs  = (cfg->video_detect != 0) ? obs->fullscreen : 0;
    int sig = (cfg->video_detect == 2) ? 1 : obs->videoSignals;
    int64_t quietNeed = (int64_t)cfg->video_quiet_seconds * 1000;

    /* 顺序照旧：先看"要不要观影"，不满足才退出观影。
       （先退出再判断会因为退出时刷新 lastInputMs 而把观影误判成退出。） */
    wantCinema = (fs && sig && (now - s->lastInputMs) >= quietNeed);
    if (wantCinema) {
      if (!s->cinemaMode) {
        s->cinemaMode = 1;
        s->idleLogged = 0;
        act |= ST_ACT_CINEMA_ENTER;
      }
      return act;   /* 不推进 usage，也不做锁屏/warn 判断（与旧实现一致） */
    }
    if (s->cinemaMode) {
      s->cinemaMode = 0;
      s->lastInputMs = now;   /* 刚看完/刚动鼠标，别立刻判闲置 */
      act |= ST_ACT_CINEMA_EXIT;
    }
  }

  /* 空闲暂停 */
  idleMs      = now - s->lastInputMs;
  idlePauseMs = (int64_t)cfg->idle_seconds * 1000;
  paused      = (cfg->idle_pause && idlePauseMs > 0 && idleMs >= idlePauseMs);

  if (paused) {
    if (!s->idleLogged) { s->idleLogged = 1; act |= ST_ACT_IDLE_ENTER; }
  } else if (s->idleLogged) {
    s->idleLogged = 0;
    if (cfg->idle_reset) {
      /* 重置在 core 里做完，调用方只负责记日志 */
      StSessInit(s, now, (int64_t)cfg->session_minutes * 60000);
      act |= ST_ACT_IDLE_NEWSESS;
    } else {
      act |= ST_ACT_IDLE_RESUME;
    }
  }

  if (!paused) s->usageMs += ST_TICK_MS;

  remain = s->sessionLenMs - s->usageMs;
  if (remain <= 0) { act |= ST_ACT_LOCK; return act; }

  if (cfg->warn_minutes > 0 &&
      remain <= (int64_t)cfg->warn_minutes * 60000 &&
      !s->warned) {
    s->warned = 1;
    act |= ST_ACT_WARN;
  }
  return act;
}
