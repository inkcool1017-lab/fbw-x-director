#include "window.h"
#include "documents.h"
#include "harness-director-runtime.h"
#include <QFileSystemModel>

namespace {
QString accountHome(const QString &data, const QString &owner) {
    if (owner.isEmpty()) return {};
    const auto key = QCryptographicHash::hash(owner.toUtf8(), QCryptographicHash::Sha256).toHex();
    return QDir(data).absoluteFilePath("agent/" + QString::fromLatin1(key));
}
bool scoped(const QString &root, const QString &entry) {
    if (root.isEmpty() || entry.isEmpty()) return false;
    const auto base = QDir::cleanPath(QFileInfo(root).absoluteFilePath());
    auto path = QDir::cleanPath(QFileInfo(entry).absoluteFilePath());
    if (path.compare(base, Qt::CaseInsensitive) && !path.startsWith(base + "/", Qt::CaseInsensitive)) return false;
    for (;;) {
        const QFileInfo info(path);
        if (!info.exists() || info.isSymLink() || info.isJunction()) return false;
        if (path.compare(base, Qt::CaseInsensitive) == 0) return true;
        path = info.absolutePath();
    }
}
bool importable(const QFileInfo &file) {
    return file.isFile() && file.size() > 0 && file.size() <= 256LL * 1024 * 1024;
}
class FileFilter final : public QSortFilterProxyModel {
  public:
    using QSortFilterProxyModel::QSortFilterProxyModel;
    bool filterAcceptsRow(int row, const QModelIndex &parent) const override {
        const auto *files = static_cast<const QFileSystemModel *>(sourceModel());
        const auto file = files->fileInfo(files->index(row, 0, parent));
        return !file.isSymLink() && !file.isJunction() && (file.isDir() || importable(file));
    }
};
struct SessionRecord { QString path, id; QDateTime modified; };
QList<SessionRecord> sessions(const QString &home) {
    QList<SessionRecord> result;
    const QDir all(home + "/sessions");
    if (!scoped(home,all.absolutePath())) return result;
    const auto dirs = QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks;
    static const QRegularExpression pattern("^session-[0-9a-f]{8}(?:-[0-9a-f]{4}){3}-[0-9a-f]{12}$");
    for (const auto &group : all.entryInfoList(dirs)) {
        if (!scoped(home,group.absoluteFilePath())) continue;
        for (const auto &session : QDir(group.absoluteFilePath()).entryInfoList({"session-*"},dirs)) {
            if (!pattern.match(session.fileName()).hasMatch()) continue;
            const QFileInfo log(session.absoluteFilePath()+"/session.v4.jsonl.zstd");
            if (log.isFile() && scoped(home,log.absoluteFilePath()))
                result.append({log.absoluteFilePath(),session.fileName(),log.lastModified()});
        }
    }
    std::sort(result.begin(),result.end(),[](const auto &a,const auto &b){return a.modified>b.modified;});
    return result;
}
}

bool Window::legacyWorkspaceAvailable() const {
    const auto home = accountHome(dataRoot_,cloud_->accountScope());
    return scoped(dataRoot_, home) &&
        (scoped(home,home+"/workspace") || scoped(home,home+"/sessions"));
}

void Window::importLegacyWorkspaceFiles() {
    if (project_.isEmpty()) throw Failure("请先打开一个项目");
    if (dirty_) throw Failure("请先保存当前表单");
    const auto owner = cloud_->accountScope(), pid = project_["id"].toString();
    const auto epoch = store_.setting("canvas-session")["identity_epoch"].toString();
    const auto home = accountHome(dataRoot_,owner), workspace = home+"/workspace";
    if (!legacyWorkspaceAvailable()) throw Failure("此账号暂无可导入的旧工作文件");
    const auto stillCurrent = [&] {
        return !startupLocked_ && owner == cloud_->accountScope() && project_["id"].toString() == pid &&
            store_.setting("canvas-session")["identity_epoch"].toString() == epoch && scoped(dataRoot_,home);
    };

    QDialog dialog(this);
    dialog.setWindowTitle("带入已有工作"); dialog.setObjectName("legacyWorkspaceFiles"); dialog.resize(690,460);
    QVBoxLayout layout(&dialog); QTabWidget tabs; layout.addWidget(&tabs);
    QFileSystemModel files; FileFilter filtered; filtered.setSourceModel(&files);
    files.setFilter(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::NoSymLinks);
    QTreeView tree; tree.setObjectName("legacyWorkspaceTree"); tabs.addTab(&tree,"工作文件");
    if (scoped(home,workspace)) {
        const auto root = filtered.mapFromSource(files.setRootPath(workspace));
        if (root.isValid()) {tree.setModel(&filtered); tree.setRootIndex(root);}
    }
    tree.setSelectionBehavior(QAbstractItemView::SelectRows);
    tree.setSelectionMode(QAbstractItemView::ExtendedSelection);
    tree.setEditTriggers(QAbstractItemView::NoEditTriggers);
    if (tree.model()) {tree.header()->setSectionResizeMode(0,QHeaderView::Stretch); tree.hideColumn(2);}
    QListWidget history; history.setObjectName("legacyHistorySessions"); tabs.addTab(&history,"历史对话");
    QLabel note; note.setWordWrap(true); layout.addWidget(&note);
    QDialogButtonBox controls; auto add = controls.addButton("添加到当前项目",QDialogButtonBox::AcceptRole);
    add->setObjectName("legacyWorkspaceImport"); controls.addButton("取消",QDialogButtonBox::RejectRole);
    layout.addWidget(&controls);
    const auto selection = [&] {
        QStringList paths;
        if (tree.selectionModel()) for (const auto &index : tree.selectionModel()->selectedRows(0)) {
            const auto file = files.fileInfo(filtered.mapToSource(index));
            if (importable(file) && scoped(workspace,file.absoluteFilePath())) paths.append(file.absoluteFilePath());
        }
        return paths;
    };
    bool historyLoaded = false;
    const auto refresh = [&] {
        if (tabs.currentIndex() == 1 && !historyLoaded) {
            historyLoaded = true;
            for (const auto &session : sessions(home)) {
                const auto title=session.modified.toString("yyyy-MM-dd HH:mm") + "  ·  " + session.id.mid(8,8);
                auto *item=new QListWidgetItem(title,&history);
                item->setData(Qt::UserRole,session.path); item->setData(Qt::UserRole+1,session.id);
            }
        }
        note.setText(tabs.currentIndex()==0 ? "选择要加入当前项目的文档、图片、音频或视频。" :
            (history.count() ? "选择一次已经结束的对话，将用户和助手的可见正文添加为 Markdown 附件。" : "此账号没有可读取的历史对话。"));
        add->setEnabled(tabs.currentIndex()==0 ? !selection().isEmpty() : history.currentItem()!=nullptr);
    };
    QObject bindings;
    if (tree.selectionModel()) connect(tree.selectionModel(),&QItemSelectionModel::selectionChanged,&bindings,refresh);
    connect(&history,&QListWidget::itemSelectionChanged,&bindings,refresh);
    connect(&tabs,&QTabWidget::currentChanged,&bindings,refresh);
    connect(&controls,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    QStringList selected;
    QByteArray transcript;
    QString recordName;
    QProcess reader;
    connect(add,&QPushButton::clicked,&dialog,[&]{
        if (!stillCurrent()) {dialog.reject();return;}
        if (tabs.currentIndex()==0) {
            selected=selection();
            if (!selected.isEmpty()) dialog.accept();
            return;
        }
        const auto *item=history.currentItem();
        if (!item) return;
        const auto log=item->data(Qt::UserRole).toString(), sid=item->data(Qt::UserRole+1).toString();
        if (!scoped(home,log) || !QFileInfo(log).isFile()) {note.setText("原对话文件已经移动。");return;}
        if (QFileInfo(log).size()>64*1024*1024) {note.setText("此对话记录超过单次导入大小。");return;}
        recordName="历史对话-"+sid.mid(8)+".md";
        tabs.setEnabled(false);add->setEnabled(false);note.setText("正在读取选中的对话…");
        reader.setProgram(QDir(HarnessDirectorRuntime::installation(appRoot_)).filePath("node.exe"));
        reader.setArguments({"-e",QString::fromUtf8(readBytes(":/director-runtime/legacy-transcript.cjs")),sid,workspace});
        auto env=QProcessEnvironment::systemEnvironment();env.remove("NODE_OPTIONS");env.remove("NODE_PATH");
        reader.setProcessEnvironment(env); reader.setStandardInputFile(log); reader.setStandardErrorFile(QProcess::nullDevice());
        reader.start();
    });
    connect(&reader,&QProcess::errorOccurred,&dialog,[&](QProcess::ProcessError error){
        if (error==QProcess::FailedToStart) {tabs.setEnabled(true);refresh();note.setText("本机对话读取组件未启动，请检查安装。");}
    });
    connect(&reader,&QProcess::finished,&dialog,[&](int code,QProcess::ExitStatus status){
        transcript=reader.readAllStandardOutput();
        if (code==0 && status==QProcess::NormalExit && !transcript.isEmpty() && stillCurrent()) {dialog.accept();return;}
        transcript.clear();tabs.setEnabled(true);refresh();
        note.setText("未能导入。请选择本账号默认工作区内已结束且记录完整的主对话。");
    });
    refresh(); const bool accepted=dialog.exec()==QDialog::Accepted;
    if (reader.state()!=QProcess::NotRunning) {reader.kill();reader.waitForFinished();}
    if (!accepted || !stillCurrent()) return;
    if (!transcript.isEmpty()) {
        QTemporaryDir scratch;
        if (!scratch.isValid()) throw Failure("无法写入已选择的对话");
        const auto file=scratch.filePath(recordName);
        writeBytes(file,transcript);
        const auto media=store_.ingest(pid,file,probeMedia(file,{}));
        attachments_.append(media["id"]); renderAttachments();
        statusBar()->showMessage("历史对话已作为文档加入当前项目",7000);
        return;
    }
    for (const auto &file:selected) if (!scoped(workspace,file)) throw Failure("选中的原文件已移动");
    importFiles(selected,true);
}
