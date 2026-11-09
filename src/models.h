#ifndef ST_MODELS_H
#define ST_MODELS_H

#include <windows.h>
#include "config.h"

/* 拉取 <api_url>/models（OpenAI 兼容），成功返回 1：
 *   ids[0..*count-1] 是模型 id（每个最多 127 字符），按服务器返回顺序。
 * 失败返回 0，why 里是中文原因（证书/端口/超时…，与识别请求同一套解释）。
 * 同步调用，最长约 10 秒，请在后台线程里调，别卡界面。 */
int ModelsFetch(const Config *cfg, WCHAR ids[][128], int maxIds, int *count,
                WCHAR *why, int whyCap);

/* 常用公开接口预置（给设置页的"常用接口"列表用）。返回个数。 */
typedef struct {
    const WCHAR *name;   /* 显示名 */
    const WCHAR *url;    /* 接口地址 */
    const WCHAR *model;  /* 建议的模型名（空=不填） */
} ApiPreset;

int  ApiPresetCount(void);
const ApiPreset *ApiPresetAt(int index);

#endif
