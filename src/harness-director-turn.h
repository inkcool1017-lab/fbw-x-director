#pragma once

#include "engine.h"
#include "harness-sdk.h"

Object runHarnessDirectorTurn(Store &store, HarnessSdk &sdk, const Object &request, const Cancel &cancel = {});
