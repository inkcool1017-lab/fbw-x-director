#pragma once
#include "engine.h"

struct AudioDecodeWindow {
    double seekStart;
    double duration;
    QString filter;
};
AudioDecodeWindow audioDecodeWindow(double start, double end, int sampleRate = 16000);
Object inspectAudio(const QString &file, const QString &ffmpeg, const Object &options = {},
                    const Cancel &cancel = {});
Array audioInspectionTests(const QString &ffmpeg);
