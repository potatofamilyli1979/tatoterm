// 会话录制与审计（P2-2）：asciinema cast v2 头/事件、旁车 metadata、
// 录制列表、导出审计 JSON、删除。
//
// 跑法：
//   tools/build_against_app.sh tools/unit-tests/session_recording.cpp /tmp/session_recording
//   QT_QPA_PLATFORM=offscreen /tmp/session_recording
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <cstdio>

#include "core/recordingstore.h"
#include "core/sessionrecorder.h"

namespace
{
int g_failures = 0;
void check(bool ok, const QString &what, const QString &detail = QString())
{
    std::printf("%s %s%s\n", ok ? "[通过]" : "[失败]", qPrintable(what),
                detail.isEmpty() ? "" : qPrintable(QStringLiteral("（%1）").arg(detail)));
    if (!ok)
        ++g_failures;
}

QByteArray readAll(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return file.readAll();
}
} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QTemporaryDir dir;
    check(dir.isValid(), QStringLiteral("临时目录可用"));

    RecordingMetadata metadata;
    metadata.sessionTitle = QStringLiteral("prod-web-01");
    metadata.protocol = QStringLiteral("ssh");
    metadata.host = QStringLiteral("prod-web-01:22");
    metadata.user = QStringLiteral("david");
    metadata.appVersion = QStringLiteral("0.9.2");

    SessionRecorder recorder;
    QString error;
    check(recorder.start(dir.path(), metadata, 120, 32, &error), QStringLiteral("开始录制"), error);
    check(recorder.isRecording() && QFile::exists(recorder.filePath()), QStringLiteral("录制文件已创建"));
    recorder.record(QByteArrayLiteral("hello\n"));
    recorder.record(QByteArrayLiteral("wörld\n"));
    // 模拟 UTF-8 多字节被拆到两个 chunk：不能录出半个字符。
    const QByteArray chinese = QStringLiteral("中").toUtf8();
    recorder.record(chinese.left(1));
    recorder.record(chinese.mid(1) + QByteArrayLiteral("x\n"));
    recorder.stop();
    check(!recorder.isRecording(), QStringLiteral("停止后不再录制"));
    const QString castPath = recorder.filePath();
    const QString metaPath = recorder.metaPath();
    check(QFile::exists(metaPath), QStringLiteral("旁车 metadata 存在"));

    const QList<QByteArray> lines = readAll(castPath).split('\n');
    check(lines.size() >= 5, QStringLiteral("cast 至少包含 header/start/2 events/stop"), QString::number(lines.size()));
    const QJsonDocument header = QJsonDocument::fromJson(lines.value(0));
    check(header.isObject() && header.object().value(QStringLiteral("version")).toInt() == 2,
          QStringLiteral("cast v2 header"));
    check(header.object().value(QStringLiteral("width")).toInt() == 120
              && header.object().value(QStringLiteral("height")).toInt() == 32,
          QStringLiteral("尺寸写入 header"));
    check(header.object().value(QStringLiteral("title")).toString() == QStringLiteral("prod-web-01"),
          QStringLiteral("会话标题写入 header"));
    const QJsonObject tato = header.object().value(QStringLiteral("tatoterm")).toObject();
    check(tato.value(QStringLiteral("user")).toString() == QStringLiteral("david")
              && tato.value(QStringLiteral("host")).toString() == QStringLiteral("prod-web-01:22"),
          QStringLiteral("who/what 元数据写入 header"));

    QVector<QJsonArray> events;
    for (int i = 1; i < lines.size(); ++i) {
        if (lines.at(i).trimmed().isEmpty())
            continue;
        const QJsonDocument doc = QJsonDocument::fromJson(lines.at(i));
        if (doc.isArray())
            events.append(doc.array());
    }
    check(events.size() == 5, QStringLiteral("start + 3 output + stop 事件"), QString::number(events.size()));
    bool dataOk = false;
    bool timeOk = true;
    double previous = -1;
    for (const QJsonArray &event : events) {
        if (event.size() < 3)
            continue;
        if (event.at(0).toDouble() < previous)
            timeOk = false;
        previous = event.at(0).toDouble();
        if (event.at(1).toString() == QStringLiteral("o")
            && (event.at(2).toString().contains(QStringLiteral("wörld"))
                || event.at(2).toString().contains(QStringLiteral("中x"))))
            dataOk = true;
    }
    check(dataOk, QStringLiteral("输出事件保留 UTF-8 内容"));
    check(timeOk, QStringLiteral("事件时间单调不减"));

    const QJsonDocument meta = QJsonDocument::fromJson(readAll(metaPath));
    check(meta.isObject() && meta.object().value(QStringLiteral("finished")).toBool(),
          QStringLiteral("metadata finished=true"));
    check(meta.object().value(QStringLiteral("events")).toString() == QStringLiteral("3"),
          QStringLiteral("metadata 记录事件数"));
    check(meta.object().value(QStringLiteral("durationMs")).toString().toLongLong() >= 0,
          QStringLiteral("metadata 有时长"));

    // 停止后再写不改变文件。
    const qint64 sizeAfterStop = QFileInfo(castPath).size();
    recorder.record(QByteArrayLiteral("late\n"));
    check(QFileInfo(castPath).size() == sizeAfterStop, QStringLiteral("停止后写入被忽略"));

    // 列表 + 导出 + 审计 JSON + 删除。
    const QVector<RecordingEntry> entries = RecordingStore::list(dir.path(), &error);
    check(error.isEmpty() && entries.size() == 1, QStringLiteral("列出 1 条录制"), error);
    if (entries.size() == 1) {
        const RecordingEntry &entry = entries.first();
        check(entry.session == QStringLiteral("prod-web-01") && entry.user == QStringLiteral("david")
                  && entry.host == QStringLiteral("prod-web-01:22") && entry.finished,
              QStringLiteral("列表字段正确"));
        check(entry.durationMs >= 0 && entry.sizeBytes > 0, QStringLiteral("列表时长/大小"));

        const QString exportDir = dir.filePath(QStringLiteral("export"));
        check(RecordingStore::exportEntry(entry, exportDir, &error), QStringLiteral("导出 cast+meta"), error);
        check(QFile::exists(exportDir + QLatin1Char('/') + QFileInfo(castPath).fileName()),
              QStringLiteral("导出文件存在"));

        const QString auditPath = dir.filePath(QStringLiteral("audit.json"));
        check(RecordingStore::exportAuditJson(entry, auditPath, &error), QStringLiteral("导出审计 JSON"), error);
        const QJsonDocument audit = QJsonDocument::fromJson(readAll(auditPath));
        check(audit.isObject() && audit.object().value(QStringLiteral("format")).toString()
                                      == QStringLiteral("tatoterm-audit-v1")
                  && audit.object().value(QStringLiteral("events")).toArray().size() == 5,
              QStringLiteral("审计 JSON 含格式/事件"), error);

        check(RecordingStore::remove(entry, &error), QStringLiteral("删除录制"), error);
        check(!QFile::exists(entry.filePath) && !QFile::exists(entry.metaPath), QStringLiteral("删除干净"));
    }

    // 坏文件不应让列表崩。
    QFile bad(dir.filePath(QStringLiteral("bad.cast")));
    bad.open(QIODevice::WriteOnly);
    bad.write("not json\n");
    bad.close();
    const QVector<RecordingEntry> badList = RecordingStore::list(dir.path(), &error);
    check(badList.isEmpty(), QStringLiteral("损坏 cast 被跳过"), QString::number(badList.size()));

    std::printf("\n%s（失败 %d 项）\n", g_failures == 0 ? "全部通过" : "有失败", g_failures);
    return g_failures == 0 ? 0 : 1;
}
