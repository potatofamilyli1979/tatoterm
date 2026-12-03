#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QPixmap>
#include <QObject>
#include <QString>
#include <QVector>
#include <functional>

class QNetworkAccessManager;
class QNetworkReply;
class QTimer;
class ProfileStore;
class CredentialStore;
class KbDocumentStore;
class TeamStore;
class MessageStore;

// 账号同步(Phase 6b)——把 ProfileStore 里的连接配置(分组/连接/标签，不含
// 密码/私钥口令)跟 server/(Django+DRF，见 docs/SERVER_ARCHITECTURE.md)之间
// 双向同步。网页端(账号管理页/论坛)走 session，这里是桌面客户端专用的
// JWT 登录 + pull/push，两套认证互不相干。
//
// 一台设备只登录一个账号，refresh token 存进系统密钥链(复用
// core/credentialstore.h 的 CredentialStore，固定 key，不用像
// ConnectionProfile::credentialRef 那样每条连接各分配一个)；access token
// 只留在内存里，进程重启后 restoreSession() 会用 refresh token 重新换一个。
//
// Phase 8c：syncNow() 现在是一条更长的链——profiles(原有) → 知识库 →
// 团队/消息，一条接一条地跑，最后才收尾(m_syncInProgress=false + emit
// syncFinished())。每一段都有自己独立的水位线(QSettings 里单独的 key)，跟
// profiles 的 "sync/lastSyncedAt" 互不影响——知识库/团队数据变化不应该动到
// profile 同步的水位线，反之亦然。attachKbStore()/attachTeamStore()/
// attachMessageStore() 都是可选的：不 attach 就跳过对应那一段，只做
// profiles 同步(向后兼容，防御性设计，实际使用中 ConnectionManagerView
// 总是三个都会 attach)。
class SyncClient : public QObject
{
    Q_OBJECT

public:
    SyncClient(ProfileStore *store, CredentialStore *credentials, QObject *parent = nullptr);
    ~SyncClient() override;

    // 一条冲突条目——push 响应里的 conflicts 数组以前直接无条件覆盖本机，
    // 现在覆盖之前先把本机原值存一份快照，供"账号与同步"页的冲突策略
    // 是"每次询问"时弹出 ConflictDialog 用。不存完整 JSON、不做泛型
    // 序列化——keepLocal 直接是一个闭包，捕获"覆盖前查出来的那个类型化
    // struct"，用户选"改回本机"时调用，内部就是调该 store 自己现成的
    // update 方法写回去(那些方法本来就会把 updated_at 打成当前时间，下次
    // push 自然会赢)，见 syncclient.cpp 里几处 stageConflict 调用点的注释。
    struct ConflictItem
    {
        QString categoryLabel; // "连接"/"分组"/"标签"/"知识库文档"/"团队"/"团队成员"
        QString itemLabel;     // 人类可读的名字
        QString localSummary;  // 本机版本一行摘要
        QString remoteSummary; // 云端版本一行摘要
        std::function<void()> keepLocal;
    };

    // 启动时调一次：从系统密钥链读 refresh token，静默尝试续上会话(不会
    // 弹任何 UI)，读不到/换 token 失败就保持"未登录"状态，用户下次要用
    // 再手动登录。
    void restoreSession();

    // rememberMe=false 时不把 refresh token 写进系统密钥链、也不记
    // sync/email 到 QSettings——本次运行仍然能正常同步(token 留在内存里)，
    // 下次启动 restoreSession() 读不到任何痕迹，自然回到未登录。
    void login(const QString &email, const QString &password, bool rememberMe = true);
    void logout();

    bool isLoggedIn() const { return !m_refreshToken.isEmpty(); }
    QString currentEmail() const { return m_email; }
    // 登录/恢复会话后异步拉回来的昵称(GET /api/me/)，拿到之前是空——调用方
    // 该有"昵称拿不到就退回邮箱"的兜底，别假设非空。
    QString currentNickname() const { return m_nickname; }
    // 同上，异步拉回来的服务端数字用户 id，拿到之前是 0。团队模块建团队/
    // 建 membership 行时需要这个来正确填 TeamMembership.user(见
    // team/teamstore.cpp createTeam() 的注释)。
    qint64 currentUserId() const { return m_userId; }
    // 用户在网页账号管理页上传的头像。没设过头像、还没下载完、或者下载失败时
    // 是空 QPixmap——调用方必须有"没有头像就退回首字母"的兜底，不能假设非空。
    // 下载完成会再发一次 profileUpdated()。
    QPixmap currentAvatar() const { return m_avatar; }
    qint64 lastSyncedAt() const;

    // 重新拉一遍 /api/me/（昵称/头像/用户 id），结果通过 profileUpdated() 回报；
    // 未登录时是安全的空操作，失败静默（断网、服务端拒绝都不改变登录状态，
    // 也不影响任何主流程）。
    //
    // 昵称和头像是**在网页账号管理页改的**（客户端只有“已同步设备”/“管理后台”
    // 两个跳浏览器的入口，没有编辑界面），而以前只有登录/恢复会话那一次会拉
    // /api/me/、进程起来之后就再也不拉了——所以用户改完回到应用看到的一直是
    // 旧昵称/旧头像，必须重启应用才生效。两个调用点就是这条反馈的修复点：
    //   ① 每轮同步开头（见 beginPullChain()）——“立即同步”和 5 分钟一次的
    //      自动同步都会带上它；
    //   ② AccountSyncPanel 显示出来的时候（showEvent()）——改完网页切回这一
    //      页/弹出账号窗口就能看到新的，不用等下一轮同步。
    void refreshProfile();

    // 账号窗口"在浏览器中注册"要拼 <server>/accounts/register/，不重复写
    // 一份服务器地址常量。用户没配过时返回内置的开发默认值。
    QString serverBaseUrl() const;
    // 设置页"服务器地址"那一行改完调这个。会归一化尾斜杠；地址真的变了就先
    // 退登录(旧服务器签的 token 和本地缓存的 server_id 对新服务器都无效)，
    // 见实现处的注释。传空字符串表示恢复默认。
    void setServerBaseUrl(const QString &url);

    // 未登录页打开时探测一下服务器是否连通(账号窗口用它决定要不要禁用
    // 登录按钮)。结果通过 serverReachabilityChecked 信号回报，不阻塞调用。
    void checkServerReachable();

    // ── 协助功能用的登录态出口（见 docs/REMOTE_ASSIST.md）────────────────
    //
    // 协助发的是自己的 REST（/api/assist/...）与 WebSocket，不属于同步链，
    // 但同样需要一条有效的 access token——而它是 SyncClient 私有的。
    //
    // forceRefresh=true 是"调用方拿到 401 之后重试"用的（access token 只有
    // 30 分钟寿命，而协助会话可能活几小时）。
    //
    // 未登录 / 刷新失败时走 onFailure（带中文原因），**不会给出空 token**；
    // 回调可能是同步触发的（本地已有 token 时），调用方不要假设"回调一定在
    // 下一轮事件循环才来"。
    using AccessTokenCallback = std::function<void(const QString &accessToken)>;
    void withAccessToken(AccessTokenCallback onReady,
                          std::function<void(const QString &error)> onFailure = nullptr,
                          bool forceRefresh = false);

    // 手动触发；登录成功后内部的自动定时器也调这个。重入调用(上一次还没
    // 跑完又被点了一次/定时器撞上手动点击)会被直接忽略，不排队。
    void syncNow();

    // ── 共享知识库（别人共享给我的文档）─────────────────────────────
    //
    // 这一组**不走 pull/push 那套同步链**：共享文档不落本地，是联网按需浏览
    // 的(见 docs/SERVER_ARCHITECTURE.md 的共享一节)。所以它们不参与
    // m_syncInProgress、不动 lastSyncedAt、不写任何本地 store，就是普通的
    // 一问一答，结果直接回调给调用它的 UI。
    //
    // 不落本地带来的好处是"退出团队后团队文档消失"不需要任何额外机制——
    // 可见性由服务端每次现算，退出之后下一次请求就查不到了。
    //
    // 回调统一是 (ok, payload, error)：ok 为假时 payload 无意义、error 是给
    // 用户看的中文提示。没登录时立刻回调失败，不发请求。
    using JsonCallback = std::function<void(bool ok, const QJsonObject &payload, const QString &error)>;

    // 协助的 REST 出口（/api/assist/...）。这类接口跟上面这些是同一类：一问一答、
    // 不落本地，所以直接复用同一条请求路径——自动带 Authorization + 设备头、
    // access token 过期自动换一次再重试、设备被撤销时走统一处理并给出中文原因。
    //
    // **不要把同步链的接口接到这里**（那套要管水位线/冲突/重入）。
    void apiPost(const QString &path, const QJsonObject &body, JsonCallback callback);
    void apiGet(const QString &path, JsonCallback callback);
    // scope 传 "team"/"public"，空字符串表示两者都要。
    void fetchSharedDocuments(const QString &scope, const QString &query, int page, JsonCallback callback);
    void fetchSharedDocument(const QString &id, JsonCallback callback);
    // 把一篇共享文档复制成我自己的一篇新文档。复制发生在服务端(见
    // knowledgebase/shared.py 的 copy_to_personal)，本地不自己造一份再 push——
    // 那样网页端和客户端会各有一份复制逻辑，迟早不一致。复制完成后调用方
    // 应该触发一次 syncNow()，副本才会出现在本地知识库里。
    void copySharedDocument(const QString &id, JsonCallback callback);

    // Phase 8c——ConnectionManagerView 构造时各调一次，把知识库/团队/消息
    // 三个 store 接给 SyncClient，syncNow() 才会跑对应的那一段。哪个不
    // attach 就跳过哪个(见类注释)。
    void attachKbStore(KbDocumentStore *store);
    void attachTeamStore(TeamStore *store);
    void attachMessageStore(MessageStore *store);

    // "账号与同步"页的三个同步分类开关——categoryId 是
    // "connections"/"kb"/"teams"，默认全部 true。不需要广播信号：跟
    // theme::zoomPercent() 一个道理，下次 syncNow() 自然读到新值，不需要
    // 中途改变已经在跑的这一轮。
    void setCategoryEnabled(const QString &categoryId, bool enabled);
    bool categoryEnabled(const QString &categoryId) const;

    // 冲突策略——"ask"(每次询问，默认)/"cloud"(以云端为准)/"local"(以本机
    // 为准)。设计稿原本是 4 选 1(多一个"按修改时间")，但那一项在这套
    // 服务端实现下(LWW 本来就按时间戳判定)跟"以云端为准"永远是同一个
    // 结果，合并掉了，见 finishSync() 的注释。
    void setConflictPolicy(const QString &policy);
    QString conflictPolicy() const;

signals:
    void loginFinished(bool ok, const QString &error);
    void logoutFinished();
    void syncStarted();
    void syncFinished(bool ok, const QString &error);
    void profileUpdated(); // currentNickname()/currentUserId() 有新值了
    void serverReachabilityChecked(bool reachable);
    // setServerBaseUrl() 真的改了地址之后发——设置页据此刷新"在浏览器中
    // 注册"这类拼服务器地址的链接。
    void serverBaseUrlChanged(const QString &url);
    // 冲突策略是"ask"时，一轮 syncNow() 跑完如果有冲突就发这个信号(不是
    // 中途暂停，见 finishSync() 的注释)——ConnectionManagerView 接住它弹
    // ConflictDialog。
    void conflictsPending(const QVector<ConflictItem> &items);

private:
    // refreshAccessToken() 失败的原因要分清楚，不能一律当成"登录失效"处理
    // (之前就是这么写的，见 handleAuthFailure() 调用处踩过的坑)：
    // AuthRejected 是服务端明确回应"这个 refresh token 不认"(过期/被吊销/
    // 服务端根本没跑起来但恰好在别的端口应答了别的东西之类边缘情况除外)，
    // 这时候本地存的登录状态确实已经作废，退回未登录、清掉密钥链里的
    // refresh token 才是对的；NetworkError 是压根没连上服务器(服务器还没
    // 启动、断网、DNS 解析失败……)，refresh token 本身没有被拒绝过，一律
    // 清掉的话就是"账号只要成功登录过，连上服务器后应该自动登录"这条反馈
    // 描述的问题——本来只是暂时连不上，却被当场登出，下次真的连上服务器
    // 也不会自动恢复，必须重新手动登录一遍。
    enum class RefreshOutcome { Success, AuthRejected, NetworkError };
    void refreshAccessToken(const std::function<void(RefreshOutcome outcome)> &onDone);
    // 每次同步开头调一次，把本机注册进服务端的"已同步设备"列表(网页账号页
    // 展示 + 撤销)。fire-and-forget，失败不影响同步本身；唯一处理的响应是
    // "这台设备已被撤销"，见实现处的注释。
    // 上面那三个共享知识库方法共用的一条请求路径——统一处理"没登录"、
    // access token 过期后换一次再重试、设备被撤销、404 这几种情况。
    // 实现就是调 apiRequest()（见 public 区的说明），只是把"资源不可见"那句
    // 提示固定成知识库语境。
    void sharedRequest(const QString &path, bool isPost, JsonCallback callback, bool isRetryAfterRefresh = false);
    // 通用的一问一答请求。notFoundMessage 是 404 时给用户看的中文提示（不同
    // 接口语境不一样：知识库是"文档不可见"，协助是"会话不存在或已结束"）。
    void apiRequest(const QString &path, bool isPost, const QJsonObject &body, JsonCallback callback,
                     bool isRetryAfterRefresh, const QString &notFoundMessage);
    // 清掉三条同步链的增量水位线，强制下一次全量同步。退登录和换服务器地址
    // 都要调，见实现处的注释。
    void resetSyncWatermarks();
    // /api/me/ 返回的头像 URL 指向服务端的 /media/，公开可取、不需要鉴权。
    // 下载完缓存到本地磁盘一份：下次启动 restoreSession() 时先用缓存把头像
    // 显示出来，不用等一次网络往返，断网时也还有。
    void fetchAvatar(const QString &url);
    void loadCachedAvatar();
    QString avatarCachePath() const;
    void sendDeviceHeartbeat();
    // 这条响应是不是"本设备已被撤销"。是的话就地清登录态、报一条明确的提示
    // 并返回 true，调用方直接 return——一轮同步里好几条请求会同时撞上，靠
    // m_deviceRevokedHandled 保证只报一次，见实现处的注释。
    bool handleDeviceRevokedIfNeeded(QNetworkReply *reply);
    // 一轮同步的入口（syncNow() 调它，不是直接调 performPull()）：先刷一遍
    // /api/me/（昵称/头像/用户 id）再进 pull 链，理由见 refreshProfile() 的
    // 注释；顺带保证 teams pull 落地时 currentUserId() 已经是新值（
    // applyTeamsPayload() 判断“这条 membership 是不是我自己”要用它，
    // 登录路径上本来就是靠这个顺序，见 restoreSession() 里 isMe 那段注释）。
    // fetchProfile() 成功失败都会回调，所以拿不到 profile 也不会把链条卡住。
    void beginPullChain();
    void performPull(bool isRetryAfterRefresh);
    void performPush();
    // pull 响应本身、以及 push 响应里的 conflicts 字段，形状都是
    // {"groups": [...], "tags": [...], "profiles": [...]}——落地到本地
    // 的逻辑完全一样，两处共用这一个方法。
    void applyEntitiesPayload(const QJsonObject &payload);
    // onDone(如果给了)在成功/失败两种情况下都会被调一次——调用方(login()/
    // restoreSession())靠它把后面的流程排到 m_userId 真正落地之后再跑，
    // 不然团队 pull 落地时 applyTeamsPayload() 判断“这条 membership 是不是
    // 我自己”用的就是还没来得及写进去的 0，见 applyTeamsPayload() 里 isMe
    // 那段注释。
    // isRetryAfterRefresh 是内部重试标志：access token 只有 30 分钟寿命，
    // 而这条请求现在每轮同步都会走（以前只有登录/恢复会话那一次，那时 token
    // 刚拿到手、必然有效），401 时先换一个 token 再重试一次，不然进程跑了
    // 半小时之后就再也刷不到新昵称了。
    void fetchProfile(const std::function<void()> &onDone = nullptr, bool isRetryAfterRefresh = false);
    void handleAuthFailure();
    void startAutoSyncTimer();
    void stopAutoSyncTimer();
    // 整条 syncNow() 链的收尾——无论走到哪一段失败/全部成功，都从这里
    // 统一 m_syncInProgress=false + emit syncFinished()。
    void finishSync(bool ok, const QString &error);

    // ---- 知识库(Phase 8c)，见 performPull() 之后紧接着调用 ----
    void performKbPull(bool isRetryAfterRefresh);
    void performKbPush();
    void applyKbDocumentsPayload(const QJsonArray &documents);
    // 文档 pull/push 都做完之后的附件同步——上传本地新增的、下载远端新增的，
    // 见 .cpp 里的详细注释。全部完成(不管每一步成功与否，网络错误只是跳过
    // 那一个文件，不中断整条链)后继续 performTeamsPull()。
    void performKbAttachmentSync();

    // ---- 团队/消息(Phase 8c) ----
    void performTeamsPull(bool isRetryAfterRefresh);
    void performTeamsPush();
    void applyTeamsPayload(const QJsonObject &payload); // 形状 {teams, memberships, messages}

    QNetworkAccessManager *m_network = nullptr;
    ProfileStore *m_store = nullptr;
    CredentialStore *m_credentials = nullptr;
    QTimer *m_autoSyncTimer = nullptr;

    KbDocumentStore *m_kbStore = nullptr;
    TeamStore *m_teamStore = nullptr;
    MessageStore *m_messageStore = nullptr;

    QString m_email;
    QString m_nickname;
    qint64 m_userId = 0;
    QPixmap m_avatar;
    // 上一次成功下载的头像 URL。Django 的 ImageField 在换头像时会覆盖同名
    // 文件(见 accounts/models.py 的 avatar_upload_path)，所以 URL 相同不代表
    // 图没变——这个字段只用来避免"同一次会话里重复下载同一个 URL"，换头像
    // 之后的更新靠每次登录/恢复会话都重新拉一遍。
    QString m_avatarUrl;
    QString m_accessToken;
    QString m_refreshToken;
    bool m_syncInProgress = false;
    // 本轮同步是否已经处理过"设备被撤销"，见 handleDeviceRevokedIfNeeded()。
    bool m_deviceRevokedHandled = false;
    // performPull() 从响应里记的服务端 server_time(毫秒)，push 成功后拿
    // 它写 sync/lastSyncedAt，不用本地墙钟——见 syncclient.cpp 里的注释。
    qint64 m_pendingWatermarkMs = 0;
    qint64 m_pendingKbWatermarkMs = 0;
    // 删除墓碑撞上"云端 updated_at 比本地删除时间还新"时，会把墓碑顶到云端
    // 时间之后并立刻重推一次；这个计数防止极端情况下无限重试（每个同步周期
    // 在 performKbPull() 开头清零）。
    int m_kbDeleteRetries = 0;
    qint64 m_pendingTeamsWatermarkMs = 0;
    // 团队/消息的同步水位线——故意不像 profiles(sync/lastSyncedAt)/知识库
    // (sync/kbLastSyncedAt)那样落盘到 QSettings。TeamStore/MessageStore 是
    // 纯内存、没有本地持久化(见 team/teamstore.h 类注释)，每次进程重启
    // m_teams 都是空的；如果水位线是跨进程持久的，重启后第一次 syncNow()
    // 会带着"上次同步到几点"的旧水位线去发增量 pull，服务端只返回"上次
    // 同步之后又变了"的那一部分(通常是空的，因为期间什么都没变)，已经
    // 同步过、但这个新进程从来没见过的团队就这样"同步成功但表现得像没
    // 保存"——这正是"团队创建后重启看不到"这个 bug 的根因，知识库不受
    // 影响是因为它的数据本来就在本地磁盘上，delta pull 拿不拿得到都无所谓。
    // 保持纯内存意味着每个新进程的第一次 syncNow() 都是一次全量 pull(足够
    // 便宜，团队数据量小)，之后同一进程内的后续同步才真正走增量。
    qint64 m_teamsWatermarkMs = 0;
    // 已经被服务端以"这个 id 属于别的账号"拒收过的文档 id。只用来**抑制重复
    // 日志**——仍然每轮重试，这样服务端那边把归属改对之后下一轮就能同步上去，
    // 不需要重启应用。见 syncclient.cpp performKbPush() 里 rejected 那段。
    QSet<QString> m_warnedRejectedKbDocIds;
    // 这一轮 kb pull 拿到的 attachments 元数据(id/document/filename/
    // updated_at/deleted_at)，先存起来，等文档 push 完、每篇文档都确认
    // 已经有 serverId 之后，performKbAttachmentSync() 再用它决定哪些附件
    // 要下载。
    QJsonArray m_pendingKbAttachmentsMeta;
    // 这一轮 syncNow() 里三段 push(profiles/kb/teams)各自遇到的冲突条目，
    // syncNow() 一开始清空，finishSync() 里按 conflictPolicy() 处理完之后
    // 也清空——不跨轮次累积。
    QVector<ConflictItem> m_pendingConflicts;
};
