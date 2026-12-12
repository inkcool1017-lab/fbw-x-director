#include "film-review.h"
#include "engine.h"
#include "native-protected-director.h"
#include "model-selection.h"
#include <QtGui/QImage>

namespace {
void need(bool value, const QString &message) { if (!value) throw Failure(message); }
template<typename Function> void rejected(Function fn) {
    bool failed = false; try { fn(); } catch (const std::exception &) { failed = true; }
    need(failed, "无效成片审查输入或回执没有拒绝");
}
Object response(const Object &request) {
    const auto input = request["input"].toObject(), observation = input["observation"].toObject();
    auto coverage = FilmReview::metadata(input);
    Object binding{{"project_id", input["current_project"].toObject()["id"]}, {"media_id", observation["media_id"]},
        {"source_sha256", observation["source_sha256"]}, {"design_basis", observation["design_basis"]}, {"observation_basis", digest(input)}};
    QStringList dimensions{"source_coverage", "action_knowledge", "cut_causality", "transcript_consistency", "audio_measurements"};
    if (!observation["anchor_frames"].toArray().isEmpty()) dimensions.append("cross_window_continuity");
    if (input.contains("benchmark_observation")) {
        const auto reference = input["benchmark_observation"].toObject();
        const auto basis = digest(Object{{"media_id", reference["media_id"]}, {"source_sha256", reference["source_sha256"]},
            {"start", reference["start"]}, {"end", reference["end"]}, {"purpose", reference["purpose"]},
            {"form", reference["form"].toString()}, {"source", reference["source"].toString()}});
        binding["benchmark"] = Object{{"media_id", reference["media_id"]}, {"source_sha256", reference["source_sha256"]},
            {"start", reference["start"]}, {"end", reference["end"]}, {"reference_basis", basis}};
        const auto expected = FilmReview::metadata({{"observation", reference}});
        Object referenceCoverage;
        for (const auto &key : {"method", "sampled_time_points", "unobserved_intervals", "continuous_playback_observed"}) referenceCoverage[key] = expected[key];
        coverage["benchmark"] = Object{{"frames", expected["frames"]}, {"coverage", referenceCoverage}, {"reference_basis", basis}};
        dimensions.append("relative_quality");
    }
    Array checks;
    for (const auto &key : dimensions) checks.append(Object{{"check_id", key}, {"status", "unverified"},
        {"time_range", Object{{"start", observation["start"]}, {"end", observation["end"]}}},
        {"observed", "合成协议回执仅记录采样范围"}, {"evidence", Array{}}, {"repair", ""}, {"repair_kind", "resample"}});
    const Object result{{"schema", "film-review-result/1"}, {"status", "observations_recorded"}, {"binding", binding}, {"coverage", coverage},
        {"checks", checks}, {"issues", checks}, {"unobserved_dimensions", Object{{"normal_speed", "unverified"}, {"full_motion", "unverified"},
            {"listening", "NOT_LISTENED_NOT_ADOPTED"}, {"adoption", "unverified"}, {"scene_av_acceptance", "unverified"}, {"episode_av_acceptance", "unverified"}}}};
    return {{"run_id", request["run_id"]}, {"seq", request["seq"]}, {"status", "completed"}, {"finish_reason", "stop"},
        {"content", QString::fromUtf8(json(result))}, {"tool_calls", Array{}},
        {"usage", Object{{"prompt_tokens", 50}, {"completion_tokens", 20}}},
        {"billing", Object{{"currency", "CNY"}, {"ledger_ref", request["request_id"]}, {"usage_cost_micros", 700},
            {"actual_charge_micros", QJsonValue()}, {"settlement", "pending_reconciliation"}}}};
}
}

Array filmReviewTests(const QString &appRoot, const QString &skillRoot) {
    Array checks;
    auto test = [&](const QString &name, const std::function<void()> &fn) {
        try { fn(); checks.append(Object{{"name", name}, {"passed", true}}); }
        catch (const std::exception &error) { checks.append(Object{{"name", name}, {"passed", false}, {"error", QString::fromUtf8(error.what())}}); }
    };
    const auto golden = QJsonDocument::fromJson(QByteArray(R"GOLDEN({
  "schema": "film-review-native-golden/1",
  "synthetic_fixture": true,
  "actual_media_reviewed": false,
  "input": {
    "stage": "P6",
    "current_project": {
      "id": "fixture",
      "bible": {}
    },
    "design": {
      "source": "她先听到敲门声，才回头。",
      "facts": [],
      "bible": {},
      "scenes": [
        {
          "id": "SC01"
        }
      ],
      "shots": [
        {
          "id": "S01",
          "scene_id": "SC01",
          "action": "听到敲门声后回头。"
        }
      ],
      "timeline": []
    },
    "observation": {
      "schema": "film-review-input/1",
      "media_id": "media-output",
      "source_sha256": "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa",
      "design_basis": "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb",
      "duration": 4,
      "start": 0,
      "end": 4,
      "frames": [
        {
          "id": "output-before",
          "sha256": "85de7764d41831bbe673cebb044da327dfcc5977b1c17be53c93712d53261875",
          "width": 1,
          "height": 1,
          "image_url": "data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAQAAAC1HAwCAAAAC0lEQVR42mP8/x8AAwMCAO+jH6kAAAAASUVORK5CYII=",
          "layout": "single_frame",
          "time_seconds": 1
        },
        {
          "id": "output-after",
          "sha256": "85de7764d41831bbe673cebb044da327dfcc5977b1c17be53c93712d53261875",
          "width": 1,
          "height": 1,
          "image_url": "data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAQAAAC1HAwCAAAAC0lEQVR42mP8/x8AAwMCAO+jH6kAAAAASUVORK5CYII=",
          "layout": "single_frame",
          "time_seconds": 3
        }
      ],
      "adopted_ranges": [
        {
          "media_id": "media-output",
          "source_sha256": "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa",
          "in": 0,
          "out": 4,
          "timeline_start": 0,
          "shot_id": "S01"
        }
      ]
    },
    "benchmark_observation": {
      "schema": "film-review-benchmark/1",
      "media_id": "media-reference",
      "source_sha256": "cccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccc",
      "duration": 20,
      "start": 10,
      "end": 20,
      "purpose": "比较所给片段中人物接收信息的可读性。",
      "form": "剧情参考",
      "frames": [
        {
          "id": "reference-before",
          "sha256": "85de7764d41831bbe673cebb044da327dfcc5977b1c17be53c93712d53261875",
          "width": 1,
          "height": 1,
          "image_url": "data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAQAAAC1HAwCAAAAC0lEQVR42mP8/x8AAwMCAO+jH6kAAAAASUVORK5CYII=",
          "layout": "single_frame",
          "time_seconds": 12
        },
        {
          "id": "reference-after",
          "sha256": "85de7764d41831bbe673cebb044da327dfcc5977b1c17be53c93712d53261875",
          "width": 1,
          "height": 1,
          "image_url": "data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAQAAAC1HAwCAAAAC0lEQVR42mP8/x8AAwMCAO+jH6kAAAAASUVORK5CYII=",
          "layout": "single_frame",
          "time_seconds": 18
        }
      ]
    }
  },
  "input_basis": "f28dd3fafd55243573a424ccdba8c76eeb77a6bc5c01bab376a446aeb87c27f4",
  "raw_model_result": {
    "checks": [
      {
        "check_id": "source_coverage",
        "status": "unverified",
        "time_range": {
          "start": 0,
          "end": 4
        },
        "observed": "合成合同样例，尚未进行真实感知。",
        "evidence": [],
        "repair": "按实际观察补充依据。",
        "repair_kind": "resample"
      },
      {
        "check_id": "action_knowledge",
        "status": "unverified",
        "time_range": {
          "start": 0,
          "end": 4
        },
        "observed": "合成合同样例，尚未进行真实感知。",
        "evidence": [],
        "repair": "按实际观察补充依据。",
        "repair_kind": "resample"
      },
      {
        "check_id": "cut_causality",
        "status": "unverified",
        "time_range": {
          "start": 0,
          "end": 4
        },
        "observed": "合成合同样例，尚未进行真实感知。",
        "evidence": [],
        "repair": "按实际观察补充依据。",
        "repair_kind": "resample"
      },
      {
        "check_id": "transcript_consistency",
        "status": "unverified",
        "time_range": {
          "start": 0,
          "end": 4
        },
        "observed": "合成合同样例，尚未进行真实感知。",
        "evidence": [],
        "repair": "按实际观察补充依据。",
        "repair_kind": "resample"
      },
      {
        "check_id": "audio_measurements",
        "status": "unverified",
        "time_range": {
          "start": 0,
          "end": 4
        },
        "observed": "合成合同样例，尚未进行真实感知。",
        "evidence": [],
        "repair": "按实际观察补充依据。",
        "repair_kind": "resample"
      },
      {
        "check_id": "relative_quality",
        "status": "unverified",
        "time_range": {
          "start": 0,
          "end": 4
        },
        "observed": "合成合同样例，尚未进行真实感知。",
        "evidence": [],
        "repair": "按实际观察补充依据。",
        "repair_kind": "resample"
      }
    ]
  },
  "normalized_result": {
    "schema": "film-review-result/1",
    "status": "observations_recorded",
    "binding": {
      "project_id": "fixture",
      "media_id": "media-output",
      "source_sha256": "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa",
      "design_basis": "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb",
      "observation_basis": "f28dd3fafd55243573a424ccdba8c76eeb77a6bc5c01bab376a446aeb87c27f4",
      "benchmark": {
        "media_id": "media-reference",
        "source_sha256": "cccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccc",
        "reference_basis": "58f768d680ff3d2ad14e5e7f8b279aaf026531f1239c5c82777467854ad7ee8e",
        "start": 10,
        "end": 20
      }
    },
    "coverage": {
      "start": 0,
      "end": 4,
      "method": "decoded_frame_samples",
      "sampled_time_points": [
        1,
        3
      ],
      "unobserved_intervals": [
        {
          "start": 0,
          "end": 1
        },
        {
          "start": 1,
          "end": 3
        },
        {
          "start": 3,
          "end": 4
        }
      ],
      "continuous_playback_observed": false,
      "frames": [
        {
          "id": "output-before",
          "sha256": "85de7764d41831bbe673cebb044da327dfcc5977b1c17be53c93712d53261875",
          "width": 1,
          "height": 1,
          "layout": "single_frame",
          "sample_times": [
            1
          ]
        },
        {
          "id": "output-after",
          "sha256": "85de7764d41831bbe673cebb044da327dfcc5977b1c17be53c93712d53261875",
          "width": 1,
          "height": 1,
          "layout": "single_frame",
          "sample_times": [
            3
          ]
        }
      ],
      "benchmark": {
        "schema": "film-review-benchmark/1",
        "project_id": "fixture",
        "media_id": "media-reference",
        "source_sha256": "cccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccc",
        "duration": 20,
        "start": 10,
        "end": 20,
        "frames": [
          {
            "id": "reference-before",
            "sha256": "85de7764d41831bbe673cebb044da327dfcc5977b1c17be53c93712d53261875",
            "width": 1,
            "height": 1,
            "layout": "single_frame",
            "sample_times": [
              12
            ]
          },
          {
            "id": "reference-after",
            "sha256": "85de7764d41831bbe673cebb044da327dfcc5977b1c17be53c93712d53261875",
            "width": 1,
            "height": 1,
            "layout": "single_frame",
            "sample_times": [
              18
            ]
          }
        ],
        "dimensions": [
          "source_coverage",
          "action_knowledge",
          "cut_causality",
          "transcript_consistency",
          "audio_measurements"
        ],
        "audio": {},
        "adopted_ranges": [],
        "coverage": {
          "method": "decoded_frame_samples",
          "sampled_time_points": [
            12,
            18
          ],
          "unobserved_intervals": [
            {
              "start": 10,
              "end": 12
            },
            {
              "start": 12,
              "end": 18
            },
            {
              "start": 18,
              "end": 20
            }
          ],
          "continuous_playback_observed": false
        },
        "reference_basis": "58f768d680ff3d2ad14e5e7f8b279aaf026531f1239c5c82777467854ad7ee8e",
        "purpose": "比较所给片段中人物接收信息的可读性。",
        "form": "剧情参考",
        "source": ""
      }
    },
    "checks": [
      {
        "check_id": "source_coverage",
        "status": "unverified",
        "time_range": {
          "start": 0,
          "end": 4
        },
        "observed": "合成合同样例，尚未进行真实感知。",
        "evidence": [],
        "repair": "按实际观察补充依据。",
        "repair_kind": "resample"
      },
      {
        "check_id": "action_knowledge",
        "status": "unverified",
        "time_range": {
          "start": 0,
          "end": 4
        },
        "observed": "合成合同样例，尚未进行真实感知。",
        "evidence": [],
        "repair": "按实际观察补充依据。",
        "repair_kind": "resample"
      },
      {
        "check_id": "cut_causality",
        "status": "unverified",
        "time_range": {
          "start": 0,
          "end": 4
        },
        "observed": "合成合同样例，尚未进行真实感知。",
        "evidence": [],
        "repair": "按实际观察补充依据。",
        "repair_kind": "resample"
      },
      {
        "check_id": "transcript_consistency",
        "status": "unverified",
        "time_range": {
          "start": 0,
          "end": 4
        },
        "observed": "合成合同样例，尚未进行真实感知。",
        "evidence": [],
        "repair": "按实际观察补充依据。",
        "repair_kind": "resample"
      },
      {
        "check_id": "audio_measurements",
        "status": "unverified",
        "time_range": {
          "start": 0,
          "end": 4
        },
        "observed": "合成合同样例，尚未进行真实感知。",
        "evidence": [],
        "repair": "按实际观察补充依据。",
        "repair_kind": "resample"
      },
      {
        "check_id": "relative_quality",
        "status": "unverified",
        "time_range": {
          "start": 0,
          "end": 4
        },
        "observed": "合成合同样例，尚未进行真实感知。",
        "evidence": [],
        "repair": "按实际观察补充依据。",
        "repair_kind": "resample"
      }
    ],
    "findings": [],
    "issues": [
      {
        "check_id": "source_coverage",
        "status": "unverified",
        "time_range": {
          "start": 0,
          "end": 4
        },
        "observed": "合成合同样例，尚未进行真实感知。",
        "evidence": [],
        "repair": "按实际观察补充依据。",
        "repair_kind": "resample"
      },
      {
        "check_id": "action_knowledge",
        "status": "unverified",
        "time_range": {
          "start": 0,
          "end": 4
        },
        "observed": "合成合同样例，尚未进行真实感知。",
        "evidence": [],
        "repair": "按实际观察补充依据。",
        "repair_kind": "resample"
      },
      {
        "check_id": "cut_causality",
        "status": "unverified",
        "time_range": {
          "start": 0,
          "end": 4
        },
        "observed": "合成合同样例，尚未进行真实感知。",
        "evidence": [],
        "repair": "按实际观察补充依据。",
        "repair_kind": "resample"
      },
      {
        "check_id": "transcript_consistency",
        "status": "unverified",
        "time_range": {
          "start": 0,
          "end": 4
        },
        "observed": "合成合同样例，尚未进行真实感知。",
        "evidence": [],
        "repair": "按实际观察补充依据。",
        "repair_kind": "resample"
      },
      {
        "check_id": "audio_measurements",
        "status": "unverified",
        "time_range": {
          "start": 0,
          "end": 4
        },
        "observed": "合成合同样例，尚未进行真实感知。",
        "evidence": [],
        "repair": "按实际观察补充依据。",
        "repair_kind": "resample"
      },
      {
        "check_id": "relative_quality",
        "status": "unverified",
        "time_range": {
          "start": 0,
          "end": 4
        },
        "observed": "合成合同样例，尚未进行真实感知。",
        "evidence": [],
        "repair": "按实际观察补充依据。",
        "repair_kind": "resample"
      }
    ],
    "relative_quality": {
      "check_id": "relative_quality",
      "status": "unverified",
      "time_range": {
        "start": 0,
        "end": 4
      },
      "observed": "合成合同样例，尚未进行真实感知。",
      "evidence": [],
      "repair": "按实际观察补充依据。",
      "repair_kind": "resample"
    },
    "unobserved_dimensions": {
      "full_motion": "unverified",
      "normal_speed": "unverified",
      "listening": "NOT_LISTENED_NOT_ADOPTED",
      "adoption": "unverified",
      "scene_av_acceptance": "unverified",
      "episode_av_acceptance": "unverified"
    },
    "scope": "实际采样时点、来源、ASR文字与PCM测量范围的语义观察。区间之间的运动、原速、实际声音感知及完整视听采用待对应观察。"
  }
})GOLDEN")).object();
    test("成片native与backend基准的规范输入SHA及实际对照合同一致", [&] {
        need(digest(golden["input"]) == golden["input_basis"], "C++与服务端规范输入摘要不同");
        need(FilmReview::validate(golden["input"].toObject(), golden["normalized_result"].toObject())["schema"] == "film-review-result/1", "双边基准未通过");
    });
    test("成片语义拒绝错源错设计改时点及越权听检采用", [&] {
        const auto input = golden["input"].toObject(), baseline = golden["normalized_result"].toObject();
        auto altered = baseline, binding = altered["binding"].toObject();
        binding["source_sha256"] = QString(64, '0'); altered["binding"] = binding;
        rejected([&] { FilmReview::validate(input, altered); });
        altered = baseline; auto coverage = altered["coverage"].toObject(); coverage["unobserved_intervals"] = Array{}; altered["coverage"] = coverage;
        rejected([&] { FilmReview::validate(input, altered); });
        for (const auto &key : {"normal_speed", "listening", "adoption", "scene_av_acceptance", "episode_av_acceptance"}) {
            altered = baseline; auto dimensions = altered["unobserved_dimensions"].toObject(); dimensions[key] = "passed"; altered["unobserved_dimensions"] = dimensions;
            rejected([&] { FilmReview::validate(input, altered); });
        }
    });
    QTemporaryDir directory; Store store(directory.path());
    const auto projectId = store.create("实际解码成片语义回归", "角色先听到声音再转头。")["id"].toString();
    const auto initial = ModelSelection::choose(store, projectId, store.get(projectId)["revision"].toInt(), "wan3", {}, {{"actor", "user_interface"}});
    store.save(projectId, initial["revision"].toInt(), {{"bible", Object{{"visual", "保留真实视觉设计"}, {"review", "AUTHOR_SELF_PASS"}}},
        {"scenes", Array{Object{{"id", "SC"}, {"direction", Object{{"camera", "保留真实场面设计"}, {"review", "AUTHOR_SELF_PASS"}}}}}}}, "独立审查自评隔离夹具");
    const auto file = directory.path() + "/actual.mp4";
    QProcess encoder;
    encoder.start(appRoot + "/tools/ffmpeg.exe", {"-v", "error", "-f", "lavfi", "-i", "testsrc2=size=160x90:rate=12",
        "-t", "31", "-c:v", "mpeg4", "-q:v", "4", "-pix_fmt", "yuv420p", "-an", "-y", file});
    need(encoder.waitForFinished(60000) && encoder.exitCode() == 0, "成片实际解码夹具无法创建");
    const auto medium = store.ingest(projectId, file, probeMedia(file, appRoot + "/tools/ffmpeg.exe"));
    store.setSetting("canvas-session", {{"account_id", "film-owner"}, {"identity_epoch", "film-epoch"}});
    Engine engine(store.root(), appRoot, skillRoot); engine.timer_.stop();
    Object parent;
    int posts = 0, gets = 0;
    engine.protectedTransport_ = [&](const Object &request) {
        ++posts; need(request["role"] == "film_review", "成片语义没有使用独立角色");
        const auto input = request["input"].toObject(), observation = input["observation"].toObject();
        need(observation["source_sha256"] == medium["sha256"] && input["design"].toObject()["source"] == "角色先听到声音再转头。", "原件或原稿绑定丢失");
        need(!json(input).contains("AUTHOR_SELF_PASS") && json(input["design"]).contains(QString("保留真实场面设计").toUtf8()) &&
            input["design"].toObject().contains("cut_pairs") && input["design"].toObject().contains("assets"),
            "作者自评进入独立审查或真实设计上下文丢失");
        for (const auto &value : observation["frames"].toArray()) {
            const auto frame = value.toObject();
            const auto bytes = QByteArray::fromBase64(frame["image_url"].toString().section(',', 1).toLatin1());
            const auto image = QImage::fromData(bytes);
            need(!image.isNull() && bytes.size() <= 512 * 1024 && image.width() == frame["width"].toInt() && image.height() == frame["height"].toInt() &&
                QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex()) == frame["sha256"], "提交的实际采样像素或SHA错误");
            need(frame["time_seconds"].toDouble() >= observation["start"].toDouble() && frame["time_seconds"].toDouble() <= observation["end"].toDouble(), "源实际时点超出窗口");
        }
        writeBytes(appRoot + "/acceptance/native-film-request.json", json(input, true));
        return response(request);
    };
    test("普通工具正常worker完成实际采样对照并保留未观察和费用状态", [&] {
        const Object args{{"media_id", medium["id"]}, {"semantic", true}, {"start", 1}, {"end", 2.5},
            {"reference_media_id", medium["id"]}, {"reference_start", 3}, {"reference_end", 4}};
        const auto queued = engine.callTool(store, projectId, "inspect_media", args, parent);
        engine.execute(queued["id"].toString(), std::make_shared<std::atomic_bool>(false));
        const auto job = store.job(queued["id"].toString()), result = job["result"].toObject(), semantic = result["semantic"].toObject();
        need(job["status"] == "succeeded" && result["fullDecode"] == true && posts == 1 && semantic["status"] == "observations_recorded",
            "正常成片语义入口未完成 " + QString::fromUtf8(json(Object{{"job_status", job["status"]}, {"error", job["error"]},
                {"posts", posts}, {"semantic", semantic}, {"payload", job["payload"]}, {"state", job["film_review_state"]}})));
        need(semantic["normal_speed"] == "unverified" && semantic["listening"] == "NOT_LISTENED_NOT_ADOPTED" &&
            job["service_usage"].toArray().first().toObject()["billing"].toObject()["actual_charge_micros"].isNull(), "采样冒充验收或未核账被变成0");
        const auto project = store.get(projectId);
        need(!FilmReview::states(project, store.media(projectId)).isEmpty() && !Store::reviewState(project, medium)["ready"].toBool(), "机器观察代签最终采用");
        need(engine.callTool(store, projectId, "inspect_media", args, parent)["id"] == queued["id"], "同设计同范围成功观察被重复计费排队");
    });
    test("长成片按实际区间分窗且接缝保留前窗可见上下文", [&] {
        int calls = 0;
        engine.protectedTransport_ = [&](const Object &request) {
            const auto observation = request["input"].toObject()["observation"].toObject();
            need(observation["start"] == (calls == 0 ? 0. : 29.5) && observation["end"] == (calls == 0 ? 30. : 30.75),
                "窗口没有按实际时点保留接缝上下文");
            ++calls; return response(request);
        };
        const auto queued = engine.callTool(store, projectId, "inspect_media",
            {{"media_id", medium["id"]}, {"semantic", true}, {"start", 0}, {"end", 30.75}}, parent);
        engine.execute(queued["id"].toString(), std::make_shared<std::atomic_bool>(false));
        const auto job = store.job(queued["id"].toString()), semantic = job["result"].toObject()["semantic"].toObject();
        need(job["status"] == "succeeded" && calls == 2 && semantic["windows"].toArray().size() == 2 &&
            semantic["normal_speed"] == "unverified", "长段未完成实际分窗或误签连续观看");
    });
    test("复杂实际像素按真实6MiB传输自适应分窗且保留采样细节", [&] {
        const auto noisyFile = directory.path() + "/detail.mp4";
        QProcess encoder;
        encoder.start(appRoot + "/tools/ffmpeg.exe", {"-v", "error", "-f", "lavfi", "-i",
            "nullsrc=size=1024x576:rate=8,geq=lum='random(1)*255':cb='random(2)*255':cr='random(3)*255'",
            "-t", "1", "-c:v", "mpeg4", "-q:v", "2", "-pix_fmt", "yuv420p", "-an", "-y", noisyFile});
        need(encoder.waitForFinished(60000) && encoder.exitCode() == 0, "高细节合成片无法创建");
        const auto noisy = store.ingest(projectId, noisyFile, probeMedia(noisyFile, appRoot + "/tools/ffmpeg.exe"));
        int calls = 0;
        engine.protectedTransport_ = [&](const Object &request) {
            ++calls; const auto input = request["input"].toObject();
            need(json(request).size() <= 6 * 1024 * 1024 - 64 * 1024, "实际普通请求仍超平台预算");
            qsizetype bytes = 0;
            for (const auto &value : input["observation"].toObject()["frames"].toArray()) {
                const auto frame = value.toObject(); bytes += frame["image_url"].toString().toUtf8().size();
                need(frame["width"] == 1024 && frame["height"] == 576, "为凑整体预算一刀降低采样像素细节");
            }
            need(bytes <= 4 * 1024 * 1024, "内联图像仍超真实预算");
            return response(request);
        };
        const auto queued = engine.callTool(store, projectId, "inspect_media", {{"media_id", noisy["id"]}, {"semantic", true}}, parent);
        engine.execute(queued["id"].toString(), std::make_shared<std::atomic_bool>(false));
        const auto job = store.job(queued["id"].toString());
        need(job["status"] == "succeeded" && calls > 1, "复杂像素未按实际编码体积分窗 " + job["error"].toString());
    });
    test("65秒后窗取得早窗及中途登场的实际锚像素且保留合法状态变化", [&] {
        const auto original = directory.path() + "/cross-window.mp4";
        QProcess encoder;
        encoder.start(appRoot + "/tools/ffmpeg.exe", {"-v", "error", "-f", "lavfi", "-i", "color=c=black:size=160x90:rate=2",
            "-vf", "drawbox=x=50:y=30:w=40:h=40:color=blue:t=fill:enable='lte(t,10)',drawbox=x=50:y=30:w=40:h=40:color=red:t=fill:enable='gte(t,60)',drawbox=x=5:y=5:w=20:h=20:color=orange:t=fill:enable='between(t,35,40)'",
            "-t", "65", "-c:v", "mpeg4", "-q:v", "2", "-pix_fmt", "yuv420p", "-an", "-y", original});
        need(encoder.waitForFinished(60000) && encoder.exitCode() == 0, "65秒连续性实际视频夹具无法创建");
        for (const bool legal : {false, true}) {
            Store archive(directory.path() + (legal ? "/legal-time-jump" : "/continuous-object"));
            const auto source = legal ? QString("物件先蓝后红。明示跳时后允许换成红色，后场状态以原稿变化为准。") :
                QString("同一物件在同一故事时段内蓝色状态连续保留，没有交接或换装安排。");
            auto project = archive.create("实际跨窗状态夹具", source); const auto pid = project["id"].toString();
            project = ModelSelection::choose(archive, pid, project["revision"].toInt(), "wan3", {}, {{"actor", "user_interface"}});
            const auto medium = archive.ingest(pid, original, probeMedia(original, appRoot + "/tools/ffmpeg.exe"));
            archive.setSetting("canvas-session", {{"account_id", "anchor-owner"}, {"identity_epoch", "anchor-epoch"}});
            Engine inspector(archive.root(), appRoot, skillRoot); inspector.timer_.stop(); int calls = 0;
            inspector.protectedTransport_ = [&](const Object &request) {
                ++calls; const auto input = request["input"].toObject(), observation = input["observation"].toObject();
                auto wire = response(request), result = QJsonDocument::fromJson(wire["content"].toString().toUtf8()).object();
                auto checks = result["checks"].toArray();
                if (observation["start"].toDouble() > 20 && observation["start"].toDouble() < 40) {
                    for (const auto &value : observation["frames"].toArray()) {
                        const auto frame = value.toObject();
                        if (frame["time_seconds"].toDouble() < 35 || frame["time_seconds"].toDouble() > 40) continue;
                        auto check = checks.first().toObject(); check["evidence"] = Array{Object{{"kind", "frame"}, {"frame_id", frame["id"]}, {"sample_index", 0}}};
                        checks[0] = check; break;
                    }
                }
                if (observation["start"].toDouble() > 50) {
                    Object early, introduced;
                    for (const auto &value : observation["anchor_frames"].toArray()) {
                        const auto frame = value.toObject();
                        need(frame["source_sha256"] == medium["sha256"] && frame["time_seconds"].toDouble() < observation["start"].toDouble() &&
                            !frame.contains("cited") && !frame.contains("review"), "过去锚不是同源实际像素或掺入评分");
                        const auto pixels = QImage::fromData(QByteArray::fromBase64(frame["image_url"].toString().section(',', 1).toLatin1()));
                        if (frame["time_seconds"].toDouble() <= 10 && pixels.pixelColor(65, 45).blue() > 150) early = frame;
                        if (frame["time_seconds"].toDouble() >= 35 && frame["time_seconds"].toDouble() <= 40 && pixels.pixelColor(10, 10).red() > 150) introduced = frame;
                    }
                    need(!early.isEmpty() && !introduced.isEmpty(), "后窗缺少远早窗或中途主体实际对应锚点");
                    const auto current = observation["frames"].toArray().last().toObject();
                    for (int index = 0; index < checks.size(); ++index) {
                        auto check = checks[index].toObject(); if (check["check_id"] != "cross_window_continuity") continue;
                        check["status"] = legal ? "passed" : "failed";
                        check["observed"] = "合成真实蓝红像素差异依所给原稿状态边界判断，仅核验协议回路。";
                        check["evidence"] = Array{Object{{"kind", "frame"}, {"frame_id", current["id"]}, {"sample_index", 0}},
                            Object{{"kind", "anchor_frame"}, {"frame_id", early["id"]}, {"sample_index", 0}},
                            Object{{"kind", "source"}, {"quote", source}}};
                        check["repair"] = legal ? "" : "核对对应生成段的持续物件状态"; checks[index] = check;
                    }
                    result["status"] = legal ? "observations_recorded" : "needs_repair";
                    writeBytes(appRoot + "/acceptance/native-film-anchor-request.json", json(input, true));
                }
                result["checks"] = checks;
                if (observation["start"].toDouble() > 50) writeBytes(appRoot + "/acceptance/native-film-anchor-receipt.json", json(result, true));
                wire["content"] = QString::fromUtf8(json(result)); return wire;
            };
            Object caller; const auto queued = inspector.callTool(archive, pid, "inspect_media", {{"media_id", medium["id"]}, {"semantic", true}}, caller);
            inspector.execute(queued["id"].toString(), std::make_shared<std::atomic_bool>(false));
            const auto job = archive.job(queued["id"].toString()), semantic = job["result"].toObject()["semantic"].toObject();
            need(job["status"] == "succeeded" && calls == 3 && semantic["status"] == (legal ? "observations_recorded" : "needs_repair") &&
                semantic["listening"] == "NOT_LISTENED_NOT_ADOPTED", "跨窗差异回路未保留源稿边界或误签听检 " + job["error"].toString());
        }
    });
    test("成片后台取消账号隔离及改稿恢复沿同原key且不重投", [&] {
        const Object args{{"media_id", medium["id"]}, {"semantic", true}, {"start", 0}, {"end", 31}};
        const auto queued = engine.callTool(store, projectId, "inspect_media", args, parent);
        auto cancel = std::make_shared<std::atomic_bool>(false); Object original;
        engine.protectedTransport_ = [&](const Object &request) {
            if (request["_http_method"] == "GET") { ++gets; return response(request); }
            ++posts; original = request; cancel->store(true);
            return Object{{"run_id", request["run_id"]}, {"seq", request["seq"]}, {"status", "pending"},
                {"poll_path", "/api/desktop/director/turn/" + request["request_id"].toString()}, {"execution_state", "running"}};
        };
        engine.execute(queued["id"].toString(), cancel);
        auto stopped = store.job(queued["id"].toString());
        need(stopped["status"] == "cancelled" && !stopped["film_review_pending"].toObject().isEmpty(),
            "取消丢失原在途回合 " + QString::fromUtf8(json(Object{{"job_status", stopped["status"]}, {"error", stopped["error"]},
                {"posts", posts}, {"semantic", stopped["result"].toObject()["semantic"]}, {"state", stopped["film_review_state"]}})));
        store.setSetting("canvas-session", {{"account_id", "other-owner"}, {"identity_epoch", "other-epoch"}});
        rejected([&] { engine.resume(queued["id"].toString()); });
        store.setSetting("canvas-session", {{"account_id", "film-owner"}, {"identity_epoch", "film-relogin"}});
        auto project = store.get(projectId); store.save(projectId, project["revision"].toInt(), {{"analysis", Object{{"structure", "用户修改设计"}}}}, "改稿");
        const auto count = posts;
        engine.protectedTransport_ = [&](const Object &request) {
            need(request["_http_method"] == "GET" && request["request_id"] == original["request_id"] && request["input"] == original["input"], "改稿或重新登录丢弃了原在途请求");
            ++gets; return response(request);
        };
        engine.resume(queued["id"].toString()); engine.execute(queued["id"].toString(), std::make_shared<std::atomic_bool>(false));
        stopped = store.job(queued["id"].toString());
        need(posts == count && gets == 1 && stopped["film_review_pending"].toObject().isEmpty() &&
            stopped["result"].toObject()["semantic"].toObject()["status"] == "stale", "恢复重投、丢失旧结果或把旧设计当成新通过");
    });
    test("旧inspect_media默认继续纯技术入口且没有语义模型调用", [&] {
        const auto count = posts;
        const auto queued = engine.callTool(store, projectId, "inspect_media", {{"media_id", medium["id"]}}, parent);
        engine.execute(queued["id"].toString(), std::make_shared<std::atomic_bool>(false));
        const auto job = store.job(queued["id"].toString());
        need(job["status"] == "succeeded" && job["result"].toObject()["fullDecode"] == true &&
            !job["result"].toObject().contains("semantic") && posts == count, "旧技术入口触发了语义付费或失效");
    });
    test("成片实际网络未知经新Store和正常工具恢复原keyGET", [&] {
        const Object args{{"media_id", medium["id"]}, {"semantic", true}, {"start", 4}, {"end", 5}};
        const auto queued = engine.callTool(store, projectId, "inspect_media", args, parent);
        Object original; int submits = 0, polls = 0;
        engine.protectedTransport_ = [&](const Object &request) -> Object {
            if (request["_http_method"] == "GET") { ++polls; throw ServiceFailure("fixture connection lost", 0, true); }
            ++submits; original = request;
            return {{"run_id", request["run_id"]}, {"seq", request["seq"]}, {"status", "pending"},
                {"poll_path", "/api/desktop/director/turn/" + request["request_id"].toString()}, {"execution_state", "running"}};
        };
        engine.execute(queued["id"].toString(), std::make_shared<std::atomic_bool>(false));
        need(store.job(queued["id"].toString())["status"] == "unknown" && submits == 1 && polls == 3,
             "网络未知被当成确定失败或新开任务");
        Store reopened(store.root()); Engine recovered(reopened.root(), appRoot, skillRoot); recovered.timer_.stop();
        recovered.protectedTransport_ = [&](const Object &request) {
            ++polls; need(request["_http_method"] == "GET" && request["request_id"] == original["request_id"] && request["input"] == original["input"],
                "断线恢复没有沿冻结输入查询"); return response(request);
        };
        const auto resumed = recovered.callTool(reopened, projectId, "inspect_media", args, parent);
        need(resumed["id"] == queued["id"], "正常工具重新创建了未知审查任务");
        recovered.execute(resumed["id"].toString(), std::make_shared<std::atomic_bool>(false));
        need(reopened.job(resumed["id"].toString())["status"] == "succeeded" && submits == 1 && polls == 4,
            "重启后重复提交或未回收原结果");
    });
    test("成片明确终结的待核验回执收口并保留原始费用历史", [&] {
        const Object args{{"media_id", medium["id"]}, {"semantic", true}, {"start", 6}, {"end", 7}};
        int calls = 0; QString original;
        engine.protectedTransport_ = [&](const Object &request) {
            ++calls; original = request["request_id"].toString();
            auto value = response(request); value["status"] = "unverified"; value["finish_reason"] = "length";
            return value;
        };
        const auto queued = engine.callTool(store, projectId, "inspect_media", args, parent);
        engine.execute(queued["id"].toString(), std::make_shared<std::atomic_bool>(false));
        const auto failed = store.job(queued["id"].toString());
        need(failed["status"] == "failed" && failed.value("film_review_pending").toObject().isEmpty() &&
            !failed["film_review_terminal_receipt"].toString().isEmpty() && !failed["service_usage"].toArray().isEmpty() &&
            failed["result"].toObject()["semantic"].toObject()["phase"] == "complete", "终结待核验仍永久在途或丢失账目");
        engine.protectedTransport_ = [&](const Object &request) {
            ++calls; need(request["request_id"] != original, "明确新任务误查已经终结的旧回执"); return response(request);
        };
        const auto next = engine.callTool(store, projectId, "inspect_media", args, parent);
        need(next["id"] != queued["id"], "明确新审查仍被旧终结任务永久锁住");
        engine.execute(next["id"].toString(), std::make_shared<std::atomic_bool>(false));
        need(calls == 2 && store.job(next["id"].toString())["status"] == "succeeded" &&
            store.job(queued["id"].toString())["status"] == "failed", "新审查覆盖旧失败记录或没有完成");
    });
    test("成片机器观察随原稿剪辑及媒体SHA改变失效", [&] {
        const auto project = store.get(projectId); const auto media = store.media(projectId);
        for (const auto &field : {"source", "timeline", "shots"}) {
            auto changed = project;
            if (QString(field) == "source") changed[field] = "新的原稿事实";
            else changed[field] = Array{Object{{"id", "changed"}}};
            for (const auto &entry : FilmReview::states(changed, media)) need(entry.toObject()["status"] == "stale", "旧观察复用了改稿或重剪依据");
        }
        auto swapped = media;
        for (int index = 0; index < swapped.size(); ++index) {
            auto entry = swapped[index].toObject(); if (entry["id"] == medium["id"]) { entry["sha256"] = QString(64, '0'); swapped[index] = entry; }
        }
        for (const auto &entry : FilmReview::states(project, swapped)) need(entry.toObject()["status"] == "stale", "媒体SHA变化未使旧观察失效");
    });
    test("成片未登录仍保存技术PCM证据且不切直连或造费用", [&] {
        const auto session = store.setting("canvas-session"); store.setSetting("canvas-session", {});
        int requests = 0; engine.protectedTransport_ = [&](const Object &) { ++requests; return Object{}; };
        const auto queued = engine.callTool(store, projectId, "inspect_media", {{"media_id", medium["id"]}, {"semantic", true}, {"start", 5}, {"end", 6}}, parent);
        engine.execute(queued["id"].toString(), std::make_shared<std::atomic_bool>(false));
        const auto job = store.job(queued["id"].toString()), result = job["result"].toObject(), semantic = result["semantic"].toObject();
        need(requests == 0 && job["status"] == "failed" && result["fullDecode"] == true && semantic["status"] == "unverified" &&
            semantic["current_observation"].toObject()["audio"].toObject()["pcm"].toObject()["source_sha256"] == medium["sha256"] &&
            !job.contains("billing") && job["error"].toString().contains("登录"), "缺登录丢失实际证据、静默调用或伪造扣款 " +
                QString::fromUtf8(json(Object{{"requests", requests}, {"status", job["status"]}, {"error", job["error"]},
                    {"fullDecode", result["fullDecode"]}, {"semantic_status", semantic["status"]}, {"billing", job.value("billing")},
                    {"pcm", semantic["current_observation"].toObject()["audio"].toObject()["pcm"]}})));
        store.setSetting("canvas-session", session);
    });
    test("视频仅当前全部候选有具体成片失败证据才可同计划重生", [&] {
        auto project = store.get(projectId);
        auto input = golden["input"].toObject(); auto observation = input["observation"].toObject();
        input.remove("benchmark_observation");
        observation["media_id"] = medium["id"]; observation["source_sha256"] = medium["sha256"];
        observation["design_basis"] = Store::contextHash(project); input["observation"] = observation;
        input["current_project"] = Object{{"id", projectId}};
        const auto wire = response({{"input", input}});
        auto window = QJsonDocument::fromJson(wire["content"].toString().toUtf8()).object();
        auto checks = window["checks"].toArray();
        auto failed = checks.first().toObject();
        failed["status"] = "failed"; failed["observed"] = "合成运动瑕疵回归夹具";
        failed["evidence"] = Array{Object{{"kind", "frame"}, {"frame_id", "output-before"}, {"sample_index", 0}}};
        failed["repair"] = "保持设计，修复所见运动瑕疵"; checks[0] = failed;
        window["checks"] = checks; window["status"] = "needs_repair";
        Object review{{"id", "film-retry-fixture"}, {"kind", "film_semantic"}, {"status", "needs_repair"},
            {"observation_protocol", FilmReview::protocol()},
            {"media_id", medium["id"]}, {"source_sha256", medium["sha256"]}, {"design_basis", Store::contextHash(project)},
            {"windows", Array{window}}, {"evidence", "本地合成失败证据，仅核验重生边界"}};
        auto save = [&](const Object &value) {
            project = store.get(projectId); auto reviews = project["reviews"].toArray();
            bool found = false;
            for (int index = 0; index < reviews.size(); ++index)
                if (reviews[index].toObject()["id"] == value["id"]) { reviews[index] = value; found = true; }
            if (!found) reviews.append(value);
            project = store.save(projectId, project["revision"].toInt(), {{"reviews", reviews}}, "合成重生边界夹具");
        };
        save(review);
        Object generated{{"status", "succeeded"}, {"result", Object{{"media", Array{medium}}}}};
        need(Engine::failedGenerationCandidate(store, projectId, generated, "fixture", "video"), "明确当前成片失败不能定向重生 " +
            QString::fromUtf8(json(Object{{"current_basis", Store::contextHash(store.get(projectId))}, {"stored_basis", review["design_basis"]},
                {"binding", window["binding"]}, {"media_kind", medium["kind"]},
                {"states", FilmReview::states(store.get(projectId), store.media(projectId))}})));
        for (const auto &state : {"queued", "running", "unknown"}) {
            auto active = generated; active["status"] = state;
            need(!Engine::failedGenerationCandidate(store, projectId, active, "fixture", "video"), "活动未知任务允许重投");
        }
        const auto other = store.ingest(projectId, file, probeMedia(file, appRoot + "/tools/ffmpeg.exe"));
        auto mixed = generated; mixed["result"] = Object{{"media", Array{medium, other}}};
        need(!Engine::failedGenerationCandidate(store, projectId, mixed, "fixture", "video"), "尚有未审候选时允许同计划重生");
        for (const auto &state : {"observations_recorded", "unverified"}) {
            auto unclear = review; unclear["status"] = state; save(unclear);
            need(!Engine::failedGenerationCandidate(store, projectId, generated, "fixture", "video"), "未知或未发现问题被当成具体失败");
        }
        auto noEvidence = review; noEvidence["windows"] = Array{}; save(noEvidence);
        need(!Engine::failedGenerationCandidate(store, projectId, generated, "fixture", "video"), "仅摘要失败没有具体依据也允许重生");
        review["design_basis"] = QString(64, '0'); save(review);
        need(!Engine::failedGenerationCandidate(store, projectId, generated, "fixture", "video"), "过期成片失败被用于新设计重生");
    });
    return checks;
}
