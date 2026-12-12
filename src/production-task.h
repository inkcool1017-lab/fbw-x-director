#pragma once
#include "store.h"

// 制作任务：把用户的一次明确授权与真实执行证据绑定，供导演回合结束判定与状态读回使用。
// 任务只保存授权范围与本轮登记，不代替生成、审查或采用回执。
namespace ProductionTask {
QString workflowGuidance();
QString kindForText(const QString &text);
bool authorizes(const QString &text);
bool authorizes(Store &store, const QString &project, const QString &text);
bool asksStatus(const QString &text);
bool pauses(const QString &text);
// Technical completion of an explicitly requested full design is not paid production authorization.
bool authorizesDesignCompletion(const QString &text);
Object create(Store &store, const Object &job);
Object latestOpen(Store &store, const QString &project);
Object evidence(Store &store, const Object &job);
Object state(Store &store, const Object &job);
Object guard(Store &store, const Object &job);
Object brief(Store &store, const Object &job);
QString statusLine(Store &store, const Object &job);
}
