/* =====================================================================
 * 会话计时核心单测（src/core/session.c）
 *
 * 这些用例对应 README / docs 里写死的计时策略。改行为必须同时改这里，
 * 否则 CI 直接红 —— 这就是把它们抽到 core 的意义。
 * ===================================================================== */
#include "core/session.h"
#include "tinytest.h"

#define MIN60  3600000LL
#define MIN5   300000LL

static StSessCfg MakeCfg(int sessionMin, int breakMin, int warnMin,
                         int idleSec, int pause, int reset,
                         int videoDetect, int quietSec) {
  StSessCfg c;
  c.session_minutes     = sessionMin;
  c.break_minutes       = breakMin;
  c.warn_minutes        = warnMin;
  c.idle_seconds        = idleSec;
  c.idle_pause          = pause;
  c.idle_reset          = reset;
  c.video_detect        = videoDetect;
  c.video_quiet_seconds = quietSec;
  return c;
}

static StSessObs MakeObs(int64_t now, int locked, int fs, int sig, int active) {
  StSessObs o;
  o.nowMs       = now;
  o.locked      = locked;
  o.fullscreen  = fs;
  o.videoSignals = sig;
  o.videoActive = active;
  return o;
}

void SessionTestsRun(void) {
  StSessCfg cfg;
  StSess s;
  StSessObs obs;
  uint32_t act;

  /* ---------- 默认配置：60 分钟限时 / 10 分钟休息 / 剩 5 分钟提醒 /
                 10 分钟无操作暂停 / 空闲后重新计时 / 观影开 ---------- */
  cfg = MakeCfg(60, 10, 5, 600, 1, 1, 1, 60);

  TT_CASE("正常推进：每秒 +1000ms，其余条件都不触发");
  StSessInit(&s, 0, MIN60);
  obs = MakeObs(1000, 0, 0, 0, 0);
  s.lastInputMs = 1000;                      /* 刚有输入 */
  act = StSessTick(&s, &cfg, &obs);
  TT_EQI(act, ST_ACT_NONE, "无副作用");
  TT_EQI(s.usageMs, 1000, "已用 1 秒");
  act = StSessTick(&s, &cfg, &obs);
  TT_EQI(s.usageMs, 2000, "已用 2 秒");
  TT_EQI(StSessRemainMs(&s), MIN60 - 2000, "剩余时间");

  TT_CASE("锁屏中：本 tick 什么都不做，也不推进计时");
  obs = MakeObs(2000, 1, 0, 0, 0);
  act = StSessTick(&s, &cfg, &obs);
  TT_EQI(act, ST_ACT_LOCKED_IGNORE, "只有 LOCKED_IGNORE");
  TT_EQI(s.usageMs, 2000, "计时不变");

  TT_CASE("空闲到达：暂停计时，并且只报一次");
  StSessInit(&s, 0, MIN60);
  s.lastInputMs = 0;
  obs = MakeObs(600000, 0, 0, 0, 0);          /* 正好 600 秒 */
  act = StSessTick(&s, &cfg, &obs);
  TT_OK((act & ST_ACT_IDLE_ENTER) != 0, "应报空闲");
  TT_EQI(s.usageMs, 0, "空闲期间不推进计时");
  act = StSessTick(&s, &cfg, &obs);
  TT_OK((act & ST_ACT_IDLE_ENTER) == 0, "空闲日志不重复");
  TT_EQI(s.usageMs, 0, "仍然不推进");

  TT_CASE("空闲结束 + idle_reset=1：重新计一整段");
  s.lastInputMs = 610000;                     /* 人回来了，有新输入 */
  obs = MakeObs(610000, 0, 0, 0, 0);
  s.usageMs = 123000;                         /* 假装之前已经用了一段 */
  act = StSessTick(&s, &cfg, &obs);
  TT_OK((act & ST_ACT_IDLE_NEWSESS) != 0, "应报新会话");
  TT_EQI(s.usageMs, 1000, "重置后本 tick 只推进 1 秒");
  TT_EQI(s.sessionLenMs, MIN60, "会话时长恢复成完整配置值");
  TT_EQI(s.warned, 0, "提醒状态清零");

  TT_CASE("空闲结束 + idle_reset=0：接着剩余时间继续，不清零");
  cfg = MakeCfg(60, 10, 5, 600, 1, 0, 1, 60);
  StSessInit(&s, 0, MIN60);
  s.usageMs = 123000;
  s.idleLogged = 1;
  s.lastInputMs = 610000;
  obs = MakeObs(610000, 0, 0, 0, 0);
  act = StSessTick(&s, &cfg, &obs);
  TT_OK((act & ST_ACT_IDLE_RESUME) != 0, "应报继续计时");
  TT_OK((act & ST_ACT_IDLE_NEWSESS) == 0, "不该报新会话");
  TT_EQI(s.usageMs, 124000, "在原用量上 +1 秒");

  TT_CASE("idle_pause=0：空闲也照常计时");
  cfg = MakeCfg(60, 10, 5, 600, 0, 1, 1, 60);
  StSessInit(&s, 0, MIN60);
  s.lastInputMs = 0;
  obs = MakeObs(700000, 0, 0, 0, 0);
  act = StSessTick(&s, &cfg, &obs);
  TT_OK((act & ST_ACT_IDLE_ENTER) == 0, "不报空闲");
  TT_EQI(s.usageMs, 1000, "照常推进");

  TT_CASE("idle_seconds=0：视为不启用空闲判定");
  cfg = MakeCfg(60, 10, 5, 0, 1, 1, 1, 60);
  StSessInit(&s, 0, MIN60);
  s.lastInputMs = 0;
  obs = MakeObs(9999999, 0, 0, 0, 0);
  act = StSessTick(&s, &cfg, &obs);
  TT_EQI(s.usageMs, 1000, "照常推进");
  TT_OK((act & ST_ACT_IDLE_ENTER) == 0, "不报空闲");

  TT_CASE("窗口化视频在播：算活动，不会被判空闲");
  cfg = MakeCfg(60, 10, 5, 600, 1, 1, 1, 60);
  StSessInit(&s, 0, MIN60);
  s.lastInputMs = 0;
  obs = MakeObs(700000, 0, /*fs*/0, /*sig*/0, /*active*/1);
  act = StSessTick(&s, &cfg, &obs);
  TT_EQI(s.lastInputMs, 700000, "空闲计时器被刷新");
  TT_OK((act & ST_ACT_IDLE_ENTER) == 0, "不报空闲");
  TT_EQI(s.usageMs, 1000, "照常计时");

  TT_CASE("全屏但不播视频（打游戏）：不刷新空闲，正常判空闲");
  StSessInit(&s, 0, MIN60);
  s.lastInputMs = 0;
  obs = MakeObs(700000, 0, /*fs*/1, /*sig*/0, /*active*/1);
  act = StSessTick(&s, &cfg, &obs);
  TT_EQI(s.lastInputMs, 0, "全屏但无视频信号：不刷新空闲计时器");
  TT_OK((act & ST_ACT_IDLE_ENTER) != 0, "报空闲");
  TT_EQI(s.usageMs, 0, "暂停计时");

  TT_CASE("观影模式进入：全屏 + 视频信号 + 安静够久");
  cfg = MakeCfg(60, 10, 5, 600, 1, 1, 1, 60);
  StSessInit(&s, 0, MIN60);
  s.lastInputMs = 0;
  obs = MakeObs(100000, 0, /*fs*/1, /*sig*/1, /*active*/1);
  act = StSessTick(&s, &cfg, &obs);
  TT_OK((act & ST_ACT_CINEMA_ENTER) != 0, "应进观影模式");
  TT_EQI(s.cinemaMode, 1, "状态置位");
  TT_EQI(s.usageMs, 0, "观影期间不计时");
  act = StSessTick(&s, &cfg, &obs);
  TT_OK((act & ST_ACT_CINEMA_ENTER) == 0, "日志不重复");

  TT_CASE("安静时间不够：不进观影");
  StSessInit(&s, 0, MIN60);
  s.lastInputMs = 60000;                      /* 只安静 40 秒 */
  obs = MakeObs(100000, 0, 1, 1, 1);
  act = StSessTick(&s, &cfg, &obs);
  TT_OK((act & ST_ACT_CINEMA_ENTER) == 0, "不够安静");
  TT_EQI(s.cinemaMode, 0, "仍在正常模式");

  TT_CASE("观影中不会到点锁屏：哪怕剩余时间已经<=0");
  StSessInit(&s, 0, 5000);
  s.usageMs = 4500;
  s.cinemaMode = 1;
  s.lastInputMs = 0;
  obs = MakeObs(100000, 0, 1, 1, 1);
  act = StSessTick(&s, &cfg, &obs);
  TT_OK((act & ST_ACT_LOCK) == 0, "观影期间不锁屏");
  TT_EQI(s.usageMs, 4500, "计时不变");

  TT_CASE("退出观影：恢复计时并把空闲计时器刷新");
  StSessInit(&s, 0, MIN60);
  s.usageMs = 4500;
  s.cinemaMode = 1;
  s.lastInputMs = 0;
  obs = MakeObs(100000, 0, /*fs*/0, /*sig*/1, /*active*/1);
  act = StSessTick(&s, &cfg, &obs);
  TT_OK((act & ST_ACT_CINEMA_EXIT) != 0, "应报退出");
  TT_EQI(s.cinemaMode, 0, "状态清零");
  TT_EQI(s.lastInputMs, 100000, "刚退出别立刻判闲置");
  TT_EQI(s.usageMs, 5500, "恢复计时：+1 秒");
  TT_OK((act & (ST_ACT_IDLE_ENTER | ST_ACT_LOCK)) == 0, "退出当 tick 不判空闲、不锁屏");

  TT_CASE("video_detect=0：观影判定整体关闭");
  cfg = MakeCfg(60, 10, 5, 600, 1, 1, 0, 60);
  StSessInit(&s, 0, MIN60);
  s.lastInputMs = 0;
  obs = MakeObs(100000, 0, 1, 1, 1);          /* 全屏 + 有信号 + 安静 100 秒 */
  act = StSessTick(&s, &cfg, &obs);
  TT_OK((act & ST_ACT_CINEMA_ENTER) == 0, "不判观影");
  TT_EQI(s.cinemaMode, 0, "状态不变");
  TT_EQI(s.usageMs, 1000, "照常计时（100000ms 还没到 600 秒空闲阈值）");
  TT_OK((act & ST_ACT_IDLE_ENTER) == 0, "也不算空闲");

  TT_CASE("video_detect=2：只看全屏，不看视频信号");
  cfg = MakeCfg(60, 10, 5, 600, 1, 1, 2, 60);
  StSessInit(&s, 0, MIN60);
  s.lastInputMs = 0;
  obs = MakeObs(100000, 0, /*fs*/1, /*sig*/0, /*active*/0);
  act = StSessTick(&s, &cfg, &obs);
  TT_OK((act & ST_ACT_CINEMA_ENTER) != 0, "全屏即算观影");

  TT_CASE("warn 只报一次");
  cfg = MakeCfg(5, 10, 1, 600, 0, 0, 0, 60);   /* 5 分钟会话，剩 1 分钟提醒 */
  StSessInit(&s, 0, MIN5);
  s.usageMs = MIN5 - 60000;                    /* 剩 60 秒 */
  obs = MakeObs(0, 0, 0, 0, 0);
  s.lastInputMs = 0;
  act = StSessTick(&s, &cfg, &obs);
  TT_OK((act & ST_ACT_WARN) != 0, "进入提醒窗口");
  TT_EQI(s.warned, 1, "标记已提醒");
  obs.nowMs = 1000;
  s.lastInputMs = 1000;
  act = StSessTick(&s, &cfg, &obs);
  TT_OK((act & ST_ACT_WARN) == 0, "同一会话只提醒一次");

  TT_CASE("到点锁屏：先 warn 后 LOCK，同一 tick 不会两个一起发");
  cfg = MakeCfg(0, 10, 5, 600, 0, 0, 0, 60);   /* session_minutes=0：靠 Init 给 2 秒 */
  StSessInit(&s, 0, 2000);
  s.lastInputMs = 0;
  obs = MakeObs(0, 0, 0, 0, 0);
  act = StSessTick(&s, &cfg, &obs);            /* usage=1000，remain=1000 <= 5 分钟 → warn */
  TT_OK((act & ST_ACT_WARN) != 0, "第一秒就进提醒窗口");
  TT_OK((act & ST_ACT_LOCK) == 0, "还没到点");
  obs.nowMs = 1;
  s.lastInputMs = 1;
  act = StSessTick(&s, &cfg, &obs);            /* usage=2000 → 到点 */
  TT_OK((act & ST_ACT_LOCK) != 0, "到点锁屏");
  TT_OK((act & ST_ACT_WARN) == 0, "锁屏那一 tick 不再补提醒");
  TT_EQI(s.usageMs, 2000, "用量停在会话上限");
  TT_EQI(StSessRemainMs(&s), 0, "剩余时间不小于 0");
}
