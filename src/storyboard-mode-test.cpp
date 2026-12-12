#include "window.h"
#include "direction-review.h"
#include "model-selection.h"

namespace {
void need(bool valid, const QString &message) { if (!valid) throw Failure(message); }
void rejected(const std::function<void()> &run) {
    bool blocked = false; try { run(); } catch (const Failure &) { blocked = true; }
    need(blocked, "预期阻止的操作实际继续执行");
}
void rejectedByStoryboardPolicy(const std::function<void()> &run) {
    try {
        run();
    } catch (const Failure &error) {
        need(QString::fromUtf8(error.what()).contains("暂停"), "操作因其他原因失败，分镜制图策略未在正常入口拦截");
        return;
    }
    throw Failure("暂停分镜制图的入口继续执行");
}
Object fixture(Store &store) {
    auto project = store.create("分镜控制隔离", "甲低头看见地面物件。");
    project = ModelSelection::choose(store, project.value("id").toString(), project.value("revision").toInt(), "wan3", {}, {{"actor","user_interface"}});
    return store.save(project.value("id").toString(), project.value("revision").toInt(),
        {{"scenes",Array{Object{{"id","scene"},{"title","场景"}}}},
         {"shots",Array{Object{{"id","S1"},{"scene_id","scene"},{"title","低头看物件"},{"duration",5},{"intent","发现物件"},{"action","甲低头"},{"camera","侧面中景"},{"sound","环境风声"},{"continuity","站姿与物件位置连续"},{"asset_ids",Array{}}}}}}, "合成夹具");
}
Object legacyFixture(Store &store) {
    store.setStoryboardImagesPaused(false, "旧图文分镜流程回归夹具显式启用制图");
    return fixture(store);
}
}
Array storyboardModeTests(const QString &appRoot, const QString &skillRoot) {
    Array checks;
    auto test=[&](const QString &name,const std::function<void()> &run){writeBytes(appRoot+"/acceptance/storyboard-mode-tests.json",json(Object{{"running",name},{"checks",checks}},true));try{run();checks.append(Object{{"name",name},{"passed",true}});}catch(const std::exception &e){checks.append(Object{{"name",name},{"passed",false},{"error",QString::fromUtf8(e.what())}});}writeBytes(appRoot+"/acceptance/storyboard-mode-tests.json",json(Object{{"checks",checks}},true));};
    test("应用默认暂停制图且正常入口继续完整文字分镜",[&]{
        QTemporaryDir temp; Store store(temp.path()); auto p=fixture(store); const auto pid=p.value("id").toString();
        const auto original=p; const auto state=store.storyboardInputState(p);
        need(store.storyboardImagesPaused()&&state.value("mode")=="prompt_only"&&state.value("project_mode")=="required", "默认暂停策略未在正常Store生效");
        need(!state.value("confirmed").toBool()&&!state.contains("decision")&&state.value("requested_mode")=="required", "应用策略伪造了用户项目选择");
        const auto plan=store.compile(pid,"S1");
        need(!plan.value("missing").toArray().contains("几何分镜图")&&!plan.value("missing").toArray().contains("图文一致性核验依据"),"暂停制图阻断文字路径");
        store.requireStoryboardReviews(p,Array{"S1"},true);
        rejectedByStoryboardPolicy([&]{store.requireStoryboardImageProduction();});
        rejectedByStoryboardPolicy([&]{store.enqueue(pid,"generation",{{"plan",Object{{"purpose","storyboard"},{"target_id","S1"}}}});});
        Engine engine(store.root(),appRoot,skillRoot); engine.timer_.stop();
        rejectedByStoryboardPolicy([&]{engine.enqueueGeneration(store,pid,"S1","storyboard");});
        Object job; const auto read=engine.callTool(store,pid,"read_project",{},job);
        need(read.value("storyboard_input_mode").toObject().value("image_policy").toObject().value("paused").toBool(),"自动导演读取缺应用策略");
        need(store.jobs(pid).isEmpty()&&store.get(pid)==original,"暂停入口误建任务或改写文字设计");
    });
    test("暂停策略跨项目和重开生效并逐项核人物道具场景",[&]{
        QTemporaryDir temp; QString pid;
        {
            Store store(temp.path()); auto p=fixture(store); pid=p.value("id").toString();
            const auto other=fixture(store); need(store.storyboardInputState(other).value("mode")=="prompt_only","新项目遗漏应用暂停");
            for (const auto &kind : QStringList{"character","prop","location"}) {
                auto shots=p.value("shots").toArray(); auto shot=shots[0].toObject(); shot["asset_ids"]=Array{"R1"}; shots[0]=shot;
                p=store.save(pid,p.value("revision").toInt(),{{"shots",shots},{"assets",Array{Object{{"id","R1"},{"kind",kind},{"title",kind},{"description","实际依赖"},{"versions",Array{}}}}}},"逐项核资产夹具");
                rejected([&]{store.requireStoryboardReviews(p,Array{"S1"},true);});
            }
            store.setStoryboardImagesPaused(true,"本轮用户要求暂时关闭分镜制图");
        }
        Store reopened(temp.path()); need(reopened.storyboardImagesPaused()&&reopened.storyboardInputState(reopened.get(pid)).value("mode")=="prompt_only","重开遗漏应用暂停");
    });
    test("暂停期间历史分镜可导入查看与恢复项目",[&]{
        QTemporaryDir temp;
        Store store(temp.path());
        auto project=fixture(store);
        const auto pid=project.value("id").toString();
        const auto file=temp.path()+"/existing-storyboard.png";
        QImage original(64,36,QImage::Format_RGB32);
        original.fill(QColor("#dbdfd1"));
        need(original.save(file),"历史图夹具未保存");
        const auto medium=store.ingest(pid,file,{{"kind","image"},{"name","已有分镜"}});
        auto shots=project.value("shots").toArray();
        auto shot=shots[0].toObject();
        shot["storyboard"]=medium.value("id");
        shot["geometry_prompt"]="历史镜头的原始制图词";
        shots[0]=shot;
        project=store.save(pid,project.value("revision").toInt(),{{"shots",shots}},"导入历史分镜");
        const auto historicalRevision=project.value("revision").toInt();
        const auto bytes=readBytes(store.mediaPath(medium.value("id").toString(),pid));
        project=store.save(pid,project.value("revision").toInt(),{{"title","历史项目修订"}},"历史项目标题修订");
        project=store.restore(pid,project.value("revision").toInt(),historicalRevision);
        need(store.storyboardImagesPaused()&&project.value("shots").toArray()[0].toObject().value("storyboard")==medium.value("id"),"暂停妨碍历史项目恢复");
        need(readBytes(store.mediaPath(medium.value("id").toString(),pid))==bytes&&!QImage(store.mediaPath(medium.value("id").toString(),pid)).isNull(),"历史分镜像素无法查看或已改变");
        need(store.compile(pid,"S1").value("references").toArray().isEmpty(),"暂停有效输入自动携带了历史分镜");
    });
    test("应用暂停和恢复保留旧项目模式审查与真实来源",[&]{
        QTemporaryDir temp; Store store(temp.path()); auto p=legacyFixture(store); const auto pid=p.value("id").toString();
        p=store.setStoryboardMode(pid,p.value("revision").toInt(),"required","旧项目真实图文选择",StoryboardModeActor::UserInterface);
        const Object review{{"id","old-board"},{"kind","storyboard"},{"target","S1"},{"status","failed"},{"evidence","旧分镜实际失败"}};
        p=store.save(pid,p.value("revision").toInt(),{{"reviews",Array{review}}},"历史图审夹具"); const auto original=p;
        store.setStoryboardImagesPaused(true,"当前应用暂时关闭分镜制图");
        need(store.storyboardInputState(p).value("mode")=="prompt_only"&&store.storyboardInputState(p).value("project_mode")=="required", "暂停未覆盖旧项目有效模式");
        store.requireStoryboardReviews(p,Array{"S1"},true);
        need(store.setStoryboardMode(pid,p.value("revision").toInt(),"required","重复原项目选择",StoryboardModeActor::UserInterface)==original,"有效临时策略破坏原选择幂等");
        store.setStoryboardImagesPaused(false,"用户恢复分镜制图");
        need(store.get(pid)==original&&store.storyboardInputState(p).value("mode")=="required", "恢复改写了原项目或来源");
        rejected([&]{store.requireStoryboardReviews(p,Array{"S1"},true);});
        p=store.setStoryboardMode(pid,p.value("revision").toInt(),"prompt_only","原项目独立选择提示词控制",StoryboardModeActor::UserInterface);
        const auto promptProject=p; store.setStoryboardImagesPaused(true,"再次暂停"); store.setStoryboardImagesPaused(false,"再次恢复");
        need(store.get(pid)==promptProject&&store.storyboardInputState(p).value("mode")=="prompt_only","恢复应用制图覆盖了项目提示词选择");
    });
    test("普通项目设置明确暂停策略并通过原生控件恢复",[&]{
        QTemporaryDir temp; Window window(temp.path(),appRoot,skillRoot); window.engine_.timer_.stop(); auto p=fixture(window.store_); const auto pid=p.value("id").toString();
        window.loadProject(pid); window.showStage(3);
        auto generate=window.findChild<QPushButton *>("generateStoryboard-S1"); need(generate&&!generate->isEnabled(),"普通分镜板仍可排产分镜图");
        window.showStage(1); auto source=qobject_cast<QPlainTextEdit *>(window.inputs_.value("source")); need(source,"缺原稿输入"); source->setPlainText("暂停策略下的原稿草稿"); window.dirty_=true;
        auto picker=window.findChild<QComboBox *>("storyboardControlMode"); auto status=window.findChild<QLabel *>("storyboardImagePolicyStatus"); auto toggle=window.findChild<QPushButton *>("toggleStoryboardImagePolicy");
        need(picker&&status&&toggle&&picker->currentData()=="required"&&status->text().contains("暂停"),"普通设置未显示原项目模式和当前应用暂停");
        toggle->click(); need(!window.store_.storyboardImagesPaused()&&source->toPlainText()=="暂停策略下的原稿草稿"&&window.dirty_,"恢复丢失原稿草稿");
        toggle->click(); need(window.store_.storyboardImagesPaused()&&window.store_.get(pid)==p,"暂停控件改写了项目选择");
        window.dirty_=false; window.showStage(3); generate=window.findChild<QPushButton *>("generateStoryboard-S1"); need(generate&&!generate->isEnabled(),"再次进入分镜板遗漏暂停");
    });
    test("分镜控制默认图文且仅真实用户确认后启用提示词模式",[&]{
        QTemporaryDir temp;Store store(temp.path());auto p=legacyFixture(store);const auto pid=p.value("id").toString();
        need(store.storyboardInputState(p).value("mode")=="required","默认模式改变");rejected([&]{store.requireStoryboardReviews(p,Array{"S1"},true);});
        const auto before=digest(DirectionReview::input(p,Array{"S1"}));
        p=store.setStoryboardMode(pid,p.value("revision").toInt(),"prompt_only","用户明确分镜图待定，本轮用提示词控制",StoryboardModeActor::UserInterface);
        const auto state=store.storyboardInputState(p);store.requireStoryboardReviews(p,Array{"S1"},true);
        need(state.value("confirmed")==true&&state.value("mode")=="prompt_only"&&state.value("decision").toObject().value("actor")=="user_ui"&&digest(DirectionReview::input(p,Array{"S1"}))!=before,"选择来源或设计依据未改变");
        need(DirectionReview::input(p,Array{"S1"}).value("bible").toObject().value("production_inputs").toObject().value("storyboard_mode")=="prompt_only","独立审查缺当前模式");
        rejected([&]{store.requireStoryboardReviews(p,Array{"missing"},true);});
    });
    test("提示词模式不依赖旧失败图审且原始证据逐字保留",[&]{
        QTemporaryDir temp;Store store(temp.path());auto p=legacyFixture(store);const auto pid=p.value("id").toString();
        const Object review{{"id","old-board"},{"kind","storyboard"},{"target","S1"},{"status","failed"},{"evidence","原图姿态错误，真实失败"}};
        p=store.save(pid,p.value("revision").toInt(),{{"reviews",Array{review}}},"保留旧失败");const auto old=p.value("reviews");
        p=store.setStoryboardMode(pid,p.value("revision").toInt(),"prompt_only","用户改为提示词控制",StoryboardModeActor::UserInterface);
        store.requireStoryboardReviews(p,Array{"S1"},true);need(p.value("reviews")==old,"旧失败回执被改写");
        p=store.setStoryboardMode(pid,p.value("revision").toInt(),"required","用户恢复图文分镜",StoryboardModeActor::UserInterface);
        rejected([&]{store.requireStoryboardReviews(p,Array{"S1"},true);});
    });
    test("Main保存暂存和伪造项目不能开启提示词模式",[&]{
        QTemporaryDir temp;Store store(temp.path());auto p=legacyFixture(store);const auto pid=p.value("id").toString();
        auto bible=p.value("bible").toObject();bible["production_inputs"]=Object{{"storyboard_mode","prompt_only"},{"storyboard_mode_decision",Object{{"actor","user_ui"}}}};
        rejected([&]{store.save(pid,p.value("revision").toInt(),{{"bible",bible}},"文字模型",true);});
        rejected([&]{store.stageDirection(pid,"draft",p.value("revision").toInt(),0,{{"bible",bible}},{},0,"伪造暂存");});
        Engine engine(store.root(),appRoot,skillRoot);engine.timer_.stop();Object job;
        rejected([&]{engine.callTool(store,pid,"set_storyboard_mode",{{"mode","prompt_only"}},job);});
        p=store.setStoryboardMode(pid,p.value("revision").toInt(),"prompt_only","实际用户选择",StoryboardModeActor::UserInterface);
        auto forged=p;forged["id"]="other-project";need(store.storyboardInputState(forged).value("mode")=="required","选择跨项目生效");
        auto badBible=p.value("bible").toObject();badBible["production_inputs"]=Object{{"storyboard_mode","required"}};
        rejected([&]{store.save(pid,p.value("revision").toInt(),{{"bible",badBible}},"删除用户决定",true);});
        const auto read=engine.callTool(store,pid,"read_project",{},job);need(read.value("storyboard_input_mode").toObject().value("mode")=="prompt_only","正常读取未给当前模式");
    });
    test("提示词模式仍先核资产且编译不虚构或自动携带分镜图",[&]{
        QTemporaryDir temp;Store store(temp.path());auto p=legacyFixture(store);const auto pid=p.value("id").toString();
        const auto before=store.compile(pid,"S1");need(before.value("missing").toArray().contains("几何分镜图"),"图文默认门缺失");
        p=store.setStoryboardMode(pid,p.value("revision").toInt(),"prompt_only","本轮提示词",StoryboardModeActor::UserInterface);
        const auto plan=store.compile(pid,"S1");need(!plan.value("missing").toArray().contains("几何分镜图")&&!plan.value("missing").toArray().contains("图文一致性核验依据")&&plan.value("references").toArray().isEmpty(),"提示词路径仍需分镜图");
        auto shots=p.value("shots").toArray();auto shot=shots[0].toObject();shot["asset_ids"]=Array{"R1"};shots[0]=shot;
        p=store.save(pid,p.value("revision").toInt(),{{"shots",shots},{"assets",Array{Object{{"id","R1"},{"kind","character"},{"title","甲"},{"description","甲的身份母板"},{"versions",Array{}}}}}},"真实资产依赖");
        rejected([&]{store.requireStoryboardReviews(p,Array{"S1"},true);});
    });
    test("分镜控制版本冲突和失败不遗留授权并支持同选择幂等",[&]{
        QTemporaryDir temp;Store store(temp.path());auto p=legacyFixture(store);const auto pid=p.value("id").toString();
        rejected([&]{store.setStoryboardMode(pid,p.value("revision").toInt()-1,"prompt_only","过时确认",StoryboardModeActor::UserInterface);});
        p=store.setStoryboardMode(pid,p.value("revision").toInt(),"prompt_only","当前确认",StoryboardModeActor::UserInterface);
        const auto repeated=store.setStoryboardMode(pid,p.value("revision").toInt(),"prompt_only","重复点击",StoryboardModeActor::UserInterface);need(repeated==p,"重复动作产生新项目版本");
        rejected([&]{store.setStoryboardMode(pid,p.value("revision").toInt(),"unknown","错误模式",StoryboardModeActor::UserInterface);});
        auto bible=p.value("bible").toObject();auto inputs=bible.value("production_inputs").toObject();inputs["storyboard_mode"]="required";bible["production_inputs"]=inputs;
        rejected([&]{store.save(pid,p.value("revision").toInt(),{{"bible",bible}},"无授权普通写入");});
    });
#if FBWX_DEVELOPER_BUILD
    test("委托测试操作使用专门正常原生入口且来源不冒充用户",[&]{
        QTemporaryDir temp;Store store(temp.path());auto p=legacyFixture(store);const auto pid=p.value("id").toString();Engine engine(store.root(),appRoot,skillRoot);engine.timer_.stop();
        const Object args{{"revision","$current"},{"mode","prompt_only"},{"reason","已获用户本轮明确指令"}};
        const Object command{{"tool","set_storyboard_mode"},{"args",args}};
        const Object request{{"schema","fbwx-director-actions/1"},{"project_id",pid},{"expected_revision",p.value("revision")},{"text","用户本轮分镜图待定，提示词控制"},{"actions",Array{command}}};
        const auto result=engine.executeDirectorActions(request);
        need(result.value("status")=="succeeded"&&store.storyboardInputState(store.get(pid)).value("decision").toObject().value("actor")=="delegated_test_operator","委托入口未保存真实来源");
    });
#endif
    test("普通项目设置确认和取消保持输入草稿并可正常选择提示词",[&]{
        QTemporaryDir temp;Window window(temp.path(),appRoot,skillRoot);window.engine_.timer_.stop();auto p=legacyFixture(window.store_);const auto pid=p.value("id").toString();window.loadProject(pid);window.showStage(1);
        auto source=qobject_cast<QPlainTextEdit *>(window.inputs_.value("source"));need(source,"缺原稿输入");source->setPlainText("未保存的原稿修改");window.dirty_=true;
        auto picker=window.findChild<QComboBox *>("storyboardControlMode");auto button=window.findChild<QPushButton *>("chooseStoryboardControl");need(picker&&button,"普通设置缺分镜控制入口");picker->setCurrentIndex(picker->findData("prompt_only"));
        QTimer action;action.setInterval(10);bool accept=false,seen=false;QObject::connect(&action,&QTimer::timeout,&window,[&]{for(auto widget:QApplication::topLevelWidgets())if(widget->objectName()=="storyboardControlDialog"){auto dialog=qobject_cast<QDialog *>(widget);action.stop();auto confirm=dialog->findChild<QPushButton *>("storyboardControlConfirm");seen=confirm&&dialog->rect().contains(QRect(confirm->mapTo(dialog,QPoint()),confirm->size()));dialog->grab().save(appRoot+QString("/acceptance/storyboard-control-dpr%1.png").arg(qRound(dialog->devicePixelRatioF()*100)));if(accept)dialog->accept();else dialog->reject();}});
        auto invoke=[&]{QTimer::singleShot(3000,&window,[]{for(auto widget:QApplication::topLevelWidgets())if(widget->objectName()=="storyboardControlDialog")qobject_cast<QDialog *>(widget)->reject();});action.start();button->click();};
        invoke();need(seen&&window.store_.get(pid).value("revision")==p.value("revision")&&source->toPlainText()=="未保存的原稿修改","取消丢稿或误写");
        accept=true;invoke();need(window.store_.storyboardInputState(window.store_.get(pid)).value("mode")=="prompt_only"&&source->toPlainText()=="未保存的原稿修改"&&window.dirty_,"确认未生效或丢原稿草稿");
    });
    return checks;
}
