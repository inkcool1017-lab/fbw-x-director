#include "overview-deck.h"

#include <QApplication>
#include <QFontDatabase>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QVBoxLayout>

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    const auto args = app.arguments();
    if (args.size() != 3) return 2;
    const auto font = QFontDatabase::addApplicationFont(args[1]);
    if (font >= 0) app.setFont(QFont(QFontDatabase::applicationFontFamilies(font).first(), 10));
    const ProductionOverview::Scene arrival{"arrival", "停电后的车站", {}};
    const ProductionOverview::Scene empty{"departure", "驶离站台", {}};
    const Array shots{
        Object{{"id", "arrival-a"}, {"scene_id", "arrival"}, {"duration", 3.5}, {"title", "空站台"},
            {"intent", "先让观众看清站台和楼梯的关系，建立人物等候的位置。"}},
        Object{{"id", "arrival-b"}, {"scene_id", "arrival"}, {"duration", 4}, {"title", "手握车票"},
            {"intent", "雨声先入。指尖缓慢松开，露出已被浸湿的单程车票。"}},
        Object{{"id", "arrival-c"}, {"scene_id", "arrival"}, {"duration", 2.5}, {"title", "对面灯光熄灭"},
            {"intent", "亮光消失后保持半拍，切向她的视线。"}},
        Object{{"id", "arrival-d"}, {"scene_id", "arrival"}, {"duration", 4.5}, {"title", "回头寻找声源"},
            {"intent", "先听到左侧的脚步。眼神先偏移，肩膀再跟着转。"}},
        Object{{"id", "arrival-e"}, {"scene_id", "arrival"}, {"duration", 3}, {"title", "纸票掉进积水"},
            {"intent", "手松开后再切落点。浅水泛起一圈微小的波纹。"}},
        Object{{"id", "arrival-f"}, {"scene_id", "arrival"}, {"duration", 3}, {"title", "楼梯上有人"},
            {"intent", "黑暗里露出轮廓，停在中段，保留下一场的行动动机。"}},
        Object{{"id", "other-scene"}, {"scene_id", "elsewhere"}, {"title", "其他场次"}}};
    QWidget shell;
    shell.setStyleSheet("QWidget#previewShell {background:#eee9e3;} QLabel#previewHeading {font-size:20px;color:#252520;}");
    shell.setObjectName("previewShell");
    auto *layout = new QVBoxLayout(&shell);
    layout->setContentsMargins(28, 20, 28, 20);
    auto *header = new QLabel("制作总览");
    header->setObjectName("previewHeading");
    layout->addWidget(header);
    QString edited;
    auto *deck = new ProductionOverview::SceneDeck([&](const Object &shot) { edited = shot["id"].toString(); }, {});
    layout->addWidget(deck);
    deck->setScene(&arrival, shots);
    shell.resize(1030, 330);
    shell.show();
    app.processEvents();
    const auto actions = deck->findChildren<QPushButton *>("shotDeckEdit");
    if (actions.size() != 6) return 1;
    actions.first()->click();
    const auto *strip = deck->findChild<QScrollArea *>();
    if (edited != "arrival-a" || !strip || strip->horizontalScrollBar()->maximum() <= 0) return 1;
    if (!shell.grab().save(args[2])) return 1;
    deck->setScene(&empty, shots);
    if (deck->findChild<QLabel *>("sceneDeckSummary")->text() != "0 个镜头" ||
        !deck->findChildren<QPushButton *>("shotDeckEdit").isEmpty()) return 1;
    return 0;
}
