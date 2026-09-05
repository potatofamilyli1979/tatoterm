#pragma once

#include <QJsonObject>
#include <QString>
#include <QStringList>

// 对应设计稿"新建连接"表单(design/.../TatoTerm UI v2.dc.html 的 04)里的
// 每一个字段，落地到 ProfileStore 的 SQLite 表结构。完整字段表见
// docs/ARCHITECTURE.md 第 4 节。
enum class ConnectionProtocol { Local, Ssh, Rdp, Spice, Vnc };

QString connectionProtocolCode(ConnectionProtocol protocol); // "LOCAL"/"SSH"/...
ConnectionProtocol connectionProtocolFromCode(const QString &code);

enum class SshAuthMethod { PrivateKey, Password };

QString sshAuthMethodCode(SshAuthMethod method);
SshAuthMethod sshAuthMethodFromCode(const QString &code);

struct ConnectionGroup
{
    qint64 id = 0;
    qint64 parentId = 0; // 0 = 顶层分组
    QString name;

    // 账号同步(Phase 6b)用——serverId 空 = 这条还没同步过；updatedAt 是
    // pull/push 增量同步的依据，语义跟服务端 sync.SyncGroup 对齐，见
    // docs/SERVER_ARCHITECTURE.md。删除走 ProfileStore 内部的
    // sync_tombstones 表(本地是真删行，不是软删)，这里不需要 deletedAt。
    QString serverId;
    qint64 updatedAt = 0;
};

// 账号同步(Phase 6b)用的标签记录——跟 HostListView/GroupPanel 等界面用的
// QStringList 标签不是一回事，那些不需要关心 serverId/时间戳，继续用
// ProfileStore::listTags()；这个类型只有 SyncClient 读写。
struct ConnectionTag
{
    qint64 id = 0;
    QString name;
    QString serverId;
    qint64 updatedAt = 0;
};

struct ConnectionProfile
{
    qint64 id = 0; // 0 = 尚未保存到 ProfileStore
    QString name;
    ConnectionProtocol protocol = ConnectionProtocol::Ssh;

    QString host;
    quint16 port = 0;
    QString username;

    // 仅 SSH 用；RDP/SPICE/VNC 目前只有密码一种认证方式。
    SshAuthMethod authMethod = SshAuthMethod::PrivateKey;
    QString privateKeyPath;

    // 指向系统密钥链(libsecret / Credential Manager)里的条目 key，
    // 不直接存明文密码——见 core/credentialstore.h(Phase 1)。
    QString credentialRef;

    // SSH 跳板机：引用另一条 ConnectionProfile 的 id，落地为
    // `ssh -J <jumpHost> <host>`，0 表示不经跳板机。
    qint64 jumpHostId = 0;

    qint64 groupId = 0; // 0 = 未分组
    QStringList tags;
    bool favorite = false;

    // "登录后执行"，典型值如 `tmux attach || tmux new`。
    QString loginCommand;
    QString terminalColorScheme;

    // 各协议专属参数(分辨率策略、USB 重定向开关等)，Phase 0 暂不解读内容。
    QJsonObject protocolOptions;

    qint64 createdAt = 0;
    qint64 updatedAt = 0;
    qint64 lastConnectedAt = 0;

    // 账号同步(Phase 6b)——serverId 空 = 这条还没同步过。删除走 ProfileStore
    // 内部的 sync_tombstones 表(本地真删行)，这里不需要 deletedAt。
    QString serverId;

    bool isValid() const { return !name.isEmpty(); }
};
