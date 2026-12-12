#pragma once
#include "engine.h"
namespace CanvasProviders {
Array models(const QString &appRoot);
Object imageModel(Store &store, const QString &appRoot, const QString &purpose, const QString &requested = {});
Object imagePlan(const Object &model, const Object &plan, const QString &ratio);
Object prepare(const Object &model,const Object &node,const Array &references,const QString &prompt);
Object request(const Object &model,const Object &plan,const Array &references);
Object interpret(const Object &model,const Object &value,const QString &remote = {});
void run(Store &store,Object &job,const Cancel &cancel,const Progress &progress,
         const std::function<void(const QByteArray &,const QString &)> &save);
void tests(Array &checks,const QString &root);
}
