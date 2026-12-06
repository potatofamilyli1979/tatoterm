#pragma once

#include <QByteArray>
#include <QElapsedTimer>
#include <QFile>
#include <QString>
#include <QStringConverter>

// 会话录制的元数据。who/when/what：
//   who   = 本机登录用户 + 会话标题（通常是 user@host）
//   when  = 开始/结束时间、时长
//   what  = asciinema cast 里的终端输出事件（命令回显也在输出里）
struct RecordingMetadata
{
    QString sessionTitle;
    QString protocol; // ssh / local
    QString user;     // 本机用户
    QString host;     // 会话目标（标题或 host:port）
    QString appVersion;
    qint64 startedAtMs = 0;
};

// 写 asciinema cast v2（一行 header + 每行一个 [time, "o", data] 事件）。
// 只录**输出**，不录按键：终端回显会包含用户输入的命令，而密码输入不回显；
// 这样既能审计"执行了什么"，又不会把密码明文写进录像。
//
// 另外写一个 <file>.cast.meta.json 旁车文件给录制列表/审计导出读，避免每次
// 都去解析整个 cast。
class SessionRecorder
{
public:
    SessionRecorder();
    ~SessionRecorder();

    bool start(const QString &directory, const RecordingMetadata &metadata, int cols, int rows, QString *error);
    void record(const QByteArray &data);
    void stop();

    bool isRecording() const { return m_file.isOpen(); }
    QString filePath() const { return m_filePath; }
    QString metaPath() const { return m_filePath.isEmpty() ? QString() : m_filePath + QStringLiteral(".meta.json"); }
    qint64 durationMs() const;

private:
    void writeMeta(bool finished);

    QFile m_file;
    QString m_filePath;
    RecordingMetadata m_metadata;
    QElapsedTimer m_elapsed;
    // 终端输出可能把 UTF-8 多字节序列拆到两个 chunk；用有状态的 decoder
    // 拼起来，别在 cast 里写出半个字符。
    QStringDecoder m_decoder{QStringDecoder::Utf8};
    int m_cols = 80;
    int m_rows = 24;
    qint64 m_eventCount = 0;
};
