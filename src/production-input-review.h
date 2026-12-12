#pragma once
#include "engine.h"

namespace ProductionInputReview {
QString protocol();
Array requiredChecks();
Object input(Store &store, const Object &plan, const QString &ffmpeg, const Cancel &cancel = {});
QString basis(const Object &input);
Object verdict(const Object &input, const Object &response);
Object state(Store &store, const Object &input);
bool required(const Object &plan);
bool storyboardImage(Store &store, const Object &plan);
}
Array productionInputReviewTests(const QString &appRoot, const QString &skillRoot);
