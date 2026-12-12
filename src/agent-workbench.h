#pragma once
#include <QWidget>
#include <functional>
#include <memory>

class CloudSession;
class AgentWorkbench final : public QWidget {
public:
    AgentWorkbench(const QString &installation, const QString &dataRoot, CloudSession &cloud,
                   const std::function<void()> &director, const std::function<void()> &account,
                   QWidget *parent = nullptr);
    ~AgentWorkbench() override;
    void activate(const QString &owner);
    void reset();
    bool modelBusy() const;
    bool hostRunning() const;
private:
    struct State;
    std::unique_ptr<State> state_;
};
