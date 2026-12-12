#pragma once
#include "store.h"

namespace ImageProduction {
void validate(const Object &options);
QByteArray frame(const QByteArray &image, const Object &options, Object &metadata);
}

Array imageProductionTests();
