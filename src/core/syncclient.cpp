#include "core/syncclient.h"
#include "core/serverurl.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>
#include <QHash>
#include <QHttpMultiPart>
#include <QHttpPart>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QSet>
#include <QSettings>
#include <QSysInfo>
#include <QSharedPointer>
#include <QTimeZone>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>
#include <QUuid>
#include <algorithm>
#include <optional>

#include "core/connectionprofile.h"
#include "core/credentialstore.h"
#include "core/profilestore.h"
#include "knowledgebase/kbdocument.h"
#include "knowledgebase/kbdocumentstore.h"
#include "messages/messagemodels.h"
#include "messages/messagestore.h"
#include "team/teammodels.h"
#include "team/teamstore.h"

namespace
{
// 服务器地址。这个常量是默认值，QSettings 的 sync/serverUrl 覆盖它。
//
// 注意"可配置"是过渡手段,不是最终形态:计划是注册正式域名之后把域名写死在
// 这个常量里,设置页那一行到时候可以直接去掉(或者保留给自托管用户)。现在做
// 成可配置纯粹是因为线上服务器还只有 IP:端口、而且随时可能换,写死会让每次
// 换地址都要重新编译。所以别在这个基础上再往上叠"多服务器切换""地址历史
// 记录"之类的东西,那不是这个设计要去的方向。
constexpr const char *kDefaultServerBaseUrl = serverconfig::kDefaultServerBaseUrl;
const QString kServerUrlKey = QString::fromLatin1(serverconfig::kServerUrlKey);

// 一台设备只登录一个账号，不需要像 ConnectionProfile::credentialRef 那样
// 每条连接各分配一个 key。
const QString kRefreshTokenKey = QStringLiteral("tatoterm-sync-refresh-token");

// 本机设备标识。首次用到时生成一个 UUID 存进 QSettings，之后一直不变——
// 服务端"已同步设备"列表靠它认出"这还是那台机器"，见 server/accounts/models.py
// 的 Device。放在客户端生成而不是服务端分配:换账号登录时应该还是同一台设备,
// 服务端分配做不到。它只是个标识,不承担鉴权职责(鉴权始终是 JWT)。
const QString kDeviceIdKey = QStringLiteral("sync/deviceId");

QString localDeviceId()
{
    QSettings settings;
    QString id = settings.value(kDeviceIdKey).toString();
    if (id.isEmpty()) {
        id = QUuid::createUuid().toString(QUuid::WithoutBraces);
        settings.setValue(kDeviceIdKey, id);
    }
    return id;
}

constexpr int kAutoSyncIntervalMs = 5 * 60 * 1000;

// 本地 updated_at(groups/tags/connections/知识库文档/团队/成员关系/消息)统一
// 用毫秒精度存(见 profilestore.cpp 的 nowEpochMs() 注释)——秒级精度在"短时间
// 内连续同步"这种场景下会撞到同一秒，跟服务端(Django auto_now，微秒精度)的
// updated_at 撞到同一秒，导致 LWW 判定时"本地明明更晚，却因为截断成同一秒而
// 判负"，实测(headless 联调)真的踩到过。
qint64 isoToEpochMs(const QString &iso)
{
    QDateTime dt = QDateTime::fromString(iso, Qt::ISODateWithMs);
    if (!dt.isValid())
        dt = QDateTime::fromString(iso, Qt::ISODate);
    if (!dt.isValid()) {
        dt = QDateTime::fromString(iso.left(19), QStringLiteral("yyyy-MM-ddTHH:mm:ss"));
        dt.setTimeZone(QTimeZone::UTC);
    }
    return dt.toUTC().toMSecsSinceEpoch();
}

QString epochMsToIso(qint64 epochMs)
{
    return QDateTime::fromMSecsSinceEpoch(epochMs, QTimeZone::UTC).toString(Qt::ISODateWithMs);
}

// 服务器地址的唯一真源。写成匿名命名空间里的自由函数而不是只有
// SyncClient::serverBaseUrl() 这一个成员，是因为下面 jsonRequest() 也是自由
// 函数、拿不到 this；SyncClient::serverBaseUrl() 转调它，两边不会读出不同的值。
QString currentServerBaseUrl()
{
    return serverconfig::baseUrl();
}

QNetworkRequest jsonRequest(const QString &path, const QString &accessToken = QString())
{
    QNetworkRequest request(QUrl(currentServerBaseUrl() + path));
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    // 每个请求都带上设备标识——服务端据此维护"已同步设备"列表，并拒绝已被
    // 用户撤销的设备(见 server/accounts/permissions.py 的 DeviceNotRevoked)。
    request.setRawHeader("X-TatoTerm-Device", localDeviceId().toUtf8());
    if (!accessToken.isEmpty())
        request.setRawHeader("Authorization", "Bearer " + accessToken.toUtf8());
    return request;
}

QJsonObject readJsonObject(QNetworkReply *reply)
{
    return QJsonDocument::fromJson(reply->readAll()).object();
}

// 把一次**失败**的响应转成"能给用户看、也能进日志"的一句话：HTTP 状态码 +
// 服务端 body 里的原因。以前失败分支直接用 reply->errorString()，对 HTTP 错误
// 只会得到 "Bad Request"/"Internal Server Error" 这种没信息量的英文短语，
// 服务端 JSON body 里的 detail/errors（到底为什么拒绝）被整个丢掉——用户报
// "点立即同步报错"时，界面和日志里都查不出原因。
// **只在失败分支调用**：它会 readAll() 把 body 读走。
QString failedReplyMessage(QNetworkReply *reply)
{
    const QByteArray payload = reply->readAll();
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    QString detail;
    const QJsonObject object = QJsonDocument::fromJson(payload).object();
    if (!object.isEmpty()) {
        // DRF 的错误体两种形状：{"detail": "…"}（权限/404/500 之类）和
        // {"字段名": ["…"]}（校验失败）。前一种取 detail，后一种原样给 JSON。
        const QJsonValue value = object.value(QStringLiteral("detail"));
        if (value.isString())
            detail = value.toString();
        else
            detail = QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Compact));
    } else if (!payload.trimmed().isEmpty()) {
        // 非 JSON（比如 Django 的 HTML 错误页）：压成一行、截断，别把整页塞进日志。
        detail = QString::fromUtf8(payload).simplified();
    }
    if (detail.isEmpty())
        detail = reply->errorString();
    detail = detail.left(300);
    return status > 0 ? QStringLiteral("HTTP %1：%2").arg(status).arg(detail) : detail;
}

// 知识库独立的同步水位线 key——见 syncclient.h 类注释：跟 profiles 的
// "sync/lastSyncedAt" 互不影响。团队/消息的水位线不放在这——见
// SyncClient::m_teamsWatermarkMs 的注释，那个必须是纯内存、不能落盘。
qint64 kbLastSyncedAt()
{
    return QSettings().value(QStringLiteral("sync/kbLastSyncedAt"), 0).toLongLong();
}

// "账号与同步"页三个同步分类开关的 QSettings key——categoryId 是
// "connections"/"kb"/"teams"，非法值一律当 "connections" 处理(不会真的
// 发生，三个调用点都是字面量)。
QString categorySettingsKey(const QString &categoryId)
{
    if (categoryId == QStringLiteral("kb"))
        return QStringLiteral("sync/categoryKb");
    if (categoryId == QStringLiteral("teams"))
        return QStringLiteral("sync/categoryTeams");
    return QStringLiteral("sync/categoryConnections");
}
} // namespace

SyncClient::SyncClient(ProfileStore *store, CredentialStore *credentials, QObject *parent)
    : QObject(parent), m_store(store), m_credentials(credentials)
{
    m_network = new QNetworkAccessManager(this);
    m_autoSyncTimer = new QTimer(this);
    m_autoSyncTimer->setInterval(kAutoSyncIntervalMs);
    connect(m_autoSyncTimer, &QTimer::timeout, this, &SyncClient::syncNow);
}

SyncClient::~SyncClient() = default;

qint64 SyncClient::lastSyncedAt() const
{
    return QSettings().value(QStringLiteral("sync/lastSyncedAt"), 0).toLongLong();
}

void SyncClient::restoreSession()
{
    // 先把上次缓存的头像显示出来，不等网络——/api/me/ 那一轮回来之后如果
    // 头像换过，会再刷一次。
    loadCachedAvatar();

    m_email = QSettings().value(QStringLiteral("sync/email")).toString();
    m_credentials->load(kRefreshTokenKey, [this](bool ok, QString secret) {
        if (!ok || secret.isEmpty())
            return;
        m_refreshToken = secret;
        refreshAccessToken([this](RefreshOutcome outcome) {
            switch (outcome) {
            case RefreshOutcome::Success:
                startAutoSyncTimer();
                // 不必自己先 fetchProfile() 再 syncNow()：syncNow() 的入口
                // beginPullChain() 就是“先刷 /api/me/、再进 pull 链”，顺序跟
                // 原来一样（而且现在每轮同步都会刷，昵称/头像不再只有这一次
                // 机会）。
                // 立刻同步一次的理由：定时器 start() 只会在 5 分钟后第一次
                // 触发(kAutoSyncIntervalMs)，而 TeamStore/MessageStore 是纯
                // 内存、重启即空(见 teamstore.h 类注释)，不立刻同步的话"重启
                // app 之后团队/消息要等最多 5 分钟才会重新出现"，用户看起来
                // 就像"没保存"。
                syncNow();
                break;
            case RefreshOutcome::AuthRejected:
                handleAuthFailure(); // refresh token 已经失效(比如服务端吊销了)，退回未登录
                break;
            case RefreshOutcome::NetworkError:
                // 只是暂时连不上服务器(比如这时候 server 还没启动)，refresh
                // token 本身没问题——不清掉密钥链里的存档、不退到未登录。
                // 启动自动同步定时器，下一次定时器触发(或者用户手动点"立即
                // 同步")时如果服务器已经能连上了，会用这同一份 refresh token
                // 自动续上，不需要用户重新登录，这正是"账号只要成功登录过，
                // 连上服务器后应该自动登录"这条反馈要的效果。
                startAutoSyncTimer();
                break;
            }
        });
    });
}

QString SyncClient::serverBaseUrl() const
{
    return currentServerBaseUrl();
}

void SyncClient::setServerBaseUrl(const QString &url)
{
    // 末尾斜杠统一去掉——所有调用点都是 serverBaseUrl() + "/api/..." 这样直接
    // 拼的，用户手填时很容易带一个尾斜杠，不归一化就会拼出 //api/ 这种路径。
    QString normalized = url.trimmed();
    while (normalized.endsWith(QLatin1Char('/')))
        normalized.chop(1);
    if (normalized == serverBaseUrl())
        return;

    // 换服务器必须先退登录：access/refresh token 是旧服务器签发的，对新服务器
    // 无效。
    if (isLoggedIn())
        logout();
    // 而且必须清掉增量同步的水位线，强制下一次全量 push + pull——旧水位线是
    // 对着旧服务器那个数据库的，留着会让所有"早于它"的本地记录永远同步不到
    // 新服务器上去。**即使没登录也要清**：用户完全可以先改地址再登录。
    //
    // 这一步之前漏了，实测的后果是切换服务器之后只有切换后动过的记录同步了
    // 过去，见 resetSyncWatermarks() 的注释。
    resetSyncWatermarks();

    QSettings settings;
    if (normalized.isEmpty())
        settings.remove(kServerUrlKey);
    else
        settings.setValue(kServerUrlKey, normalized);
    emit serverBaseUrlChanged(serverBaseUrl());
}

void SyncClient::checkServerReachable()
{
    // /api/auth/token/ 只收 POST，GET 会回 405——但只要收到了 HTTP 响应就
    // 说明连得通，不需要专门开一个健康检查端点；DNS 解析失败/连接被拒/
    // 超时这些走 network-level error，不会有 HttpStatusCodeAttribute。
    //
    // 记下发请求时的地址：用户可能在结果回来之前又改了一次地址(设置页改完就会
    // 立刻重新检测)，旧地址那条请求晚到的话会把新地址的结果盖掉——比如先填错
    // 一个连不上的地址、马上改对，最后界面停在"无法连接"、登录按钮灰着。
    const QString checkedBaseUrl = serverBaseUrl();
    QNetworkReply *reply = m_network->get(jsonRequest(QStringLiteral("/api/auth/token/")));
    connect(reply, &QNetworkReply::finished, this, [this, reply, checkedBaseUrl]() {
        reply->deleteLater();
        if (checkedBaseUrl != serverBaseUrl())
            return; // 地址已经换了，这个结果不再有意义
        const bool reachable = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).isValid();
        emit serverReachabilityChecked(reachable);
    });
}

void SyncClient::refreshProfile()
{
    if (!isLoggedIn())
        return; // 未登录时没什么可拉的，也不该白白发一条请求
    // access token 过期/还没拿到的情况由 fetchProfile() 内部处理（401 时换一个
    // 再重试），这里不重复判断一遍。
    fetchProfile();
}

void SyncClient::fetchProfile(const std::function<void()> &onDone, bool isRetryAfterRefresh)
{
    QNetworkReply *reply = m_network->get(jsonRequest(QStringLiteral("/api/me/"), m_accessToken));
    connect(reply, &QNetworkReply::finished, this, [this, reply, onDone, isRetryAfterRefresh]() {
        reply->deleteLater();
        // access token 只有 30 分钟寿命，而这条请求现在**每轮同步**都要走
        // （以前只有登录/恢复会话那一次，那时 token 刚拿到手、必然有效），
        // 401 时先换一个再重试一次——不然进程跑过半小时之后就再也刷不到新
        // 昵称/新头像了，表现成“改了也没用”。
        // 换不到就静静跳过，**不在这里清登录态**：登录失效该不该处理由同步链
        // 里那些 401 分支统一决定（pull/kb/teams 三条各自都会走 handleAuthFailure()），
        // 一条附带的资料刷新不该越权把用户登出。
        if (reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 401 &&
            !isRetryAfterRefresh) {
            refreshAccessToken([this, onDone](RefreshOutcome outcome) {
                if (outcome == RefreshOutcome::Success && !m_accessToken.isEmpty()) {
                    fetchProfile(onDone, true);
                    return;
                }
                if (onDone)
                    onDone();
            });
            return;
        }
        if (reply->error() != QNetworkReply::NoError) {
            // 静默失败，昵称/user id 拿不到就继续用邮箱兜底，不打断登录/
            // 恢复会话主流程——但 onDone 仍然要调，不然调用方排在后面的
            // syncNow() 永远等不到这一步。
            if (onDone)
                onDone();
            return;
        }
        const QJsonObject o = readJsonObject(reply);
        m_nickname = o.value(QStringLiteral("nickname")).toString();
        // 团队模块建团队/建 membership 行时需要真实的服务端数字 user id
        // (见 team/teamstore.cpp createTeam() 的注释)，/api/me/ 本来就会
        // 返回它(UserSerializer 的 "id" 字段)，顺手存下来。
        m_userId = o.value(QStringLiteral("id")).toVariant().toLongLong();
        emit profileUpdated();
        // 头像单独下一次——/api/me/ 只给 URL，图本身在 /media/ 下，公开可取。
        // 放在 emit 之后：昵称/id 不该等头像下载完才生效。
        // **每次都重新下载**（不复用 m_avatarUrl 做“URL 没变就不下”）：服务端
        // 换头像时是覆盖同名文件（见 accounts/models.py 的 avatar_upload_path），
        // URL 根本不变，跳过下载就等于换不了头像。
        fetchAvatar(o.value(QStringLiteral("avatar")).toString());
        if (onDone)
            onDone();
    });
}

void SyncClient::login(const QString &email, const QString &password, bool rememberMe)
{
    // 请求体的 key 是 "email"，不是 "username"——djangorestframework-simplejwt
    // 的 TokenObtainPairSerializer 是照着服务端 User.USERNAME_FIELD 自动生成
    // 请求字段名的，服务端(accounts.User)登录身份是邮箱，见
    // docs/SERVER_ARCHITECTURE.md。
    const QJsonObject body{{QStringLiteral("email"), email}, {QStringLiteral("password"), password}};
    QNetworkReply *reply = m_network->post(jsonRequest(QStringLiteral("/api/auth/token/")),
                                            QJsonDocument(body).toJson(QJsonDocument::Compact));
    connect(reply, &QNetworkReply::finished, this, [this, reply, email, rememberMe]() {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            emit loginFinished(false, reply->errorString());
            return;
        }
        const QJsonObject obj = readJsonObject(reply);
        const QString access = obj.value(QStringLiteral("access")).toString();
        const QString refresh = obj.value(QStringLiteral("refresh")).toString();
        if (access.isEmpty() || refresh.isEmpty()) {
            emit loginFinished(false, tr("服务器返回的登录响应不完整"));
            return;
        }
        m_accessToken = access;
        m_refreshToken = refresh;
        m_email = email;
        if (rememberMe) {
            QSettings().setValue(QStringLiteral("sync/email"), email);
            m_credentials->store(kRefreshTokenKey, refresh, [this](bool ok, QString error) {
                if (!ok)
                    emit syncFinished(false, tr("登录成功，但保存登录状态到系统密钥链失败：%1").arg(error));
            });
        }
        startAutoSyncTimer();
        emit loginFinished(true, QString());
        // syncNow() 的入口是 beginPullChain()：先刷 /api/me/(昵称/头像/用户
        // id)再进 pull 链——teams pull 落地时判断"这条 membership 是不是我
        // 自己"要用 currentUserId()，所以 profile 必须先落地，见那个函数的
        // 注释。
        syncNow();
    });
}

void SyncClient::resetSyncWatermarks()
{
    // 三条同步链各自的增量水位线全部清零，强制下一次同步走全量 pull + 全量
    // push。退登录和换服务器地址都要调这个。
    //
    // 为什么必须清：push 只发"晚于水位线"的记录，pull 只问"水位线之后的变化"。
    // 换账号或换服务器之后对面是另一个数据库，本地那条旧水位线对它毫无意义
    // ——所有早于它的本地记录会被永远跳过，对新服务器来说就像从来不存在。
    //
    // 这个 bug 真的发生过：加了"服务器地址可配置"之后，用户从本地开发服务器
    // 切到线上，结果只有切换之后才动过的记录同步了过去，之前的 7 条连接和
    // 2 篇文档一条都没上去。当时以为退登录已经覆盖了这件事，实际上退登录只
    // 清了团队那一条水位线，另外两条一直留着。
    //
    // 本地记录的 server_id **不清**：它们是全局唯一的 UUID，带着原样 push
    // 到新服务器就是按同一个 id 建一份，语义正确，而且哪天切回去还能对上。
    m_teamsWatermarkMs = 0;
    QSettings settings;
    settings.remove(QStringLiteral("sync/lastSyncedAt"));
    settings.remove(QStringLiteral("sync/kbLastSyncedAt"));
}

void SyncClient::logout()
{
    stopAutoSyncTimer();
    m_accessToken.clear();
    m_refreshToken.clear();
    m_email.clear();
    m_nickname.clear();
    m_userId = 0;
    m_avatar = QPixmap();
    m_avatarUrl.clear();
    QFile::remove(avatarCachePath());
    resetSyncWatermarks();
    m_credentials->remove(kRefreshTokenKey);
    QSettings().remove(QStringLiteral("sync/email"));
    emit logoutFinished();
}

void SyncClient::handleAuthFailure()
{
    stopAutoSyncTimer();
    m_accessToken.clear();
    m_refreshToken.clear();
    m_credentials->remove(kRefreshTokenKey);
    emit syncFinished(false, tr("登录状态已失效，请重新登录"));
}

void SyncClient::startAutoSyncTimer()
{
    if (!m_autoSyncTimer->isActive())
        m_autoSyncTimer->start();
}

void SyncClient::stopAutoSyncTimer()
{
    m_autoSyncTimer->stop();
}

void SyncClient::attachKbStore(KbDocumentStore *store)
{
    m_kbStore = store;
}

void SyncClient::attachTeamStore(TeamStore *store)
{
    // TeamStore 是 ConnectionManagerView 自己 new 出来的、随窗口生命周期走的
    // (见 connectionmanagerview.cpp)——"关闭窗口时"设成"退出程序"(或者哪怕
    // 是"最小化"，只要真的走到窗口被销毁那条分支)会让 SessionWindow 连带
    // ConnectionManagerView/TeamStore 一起析构，之后从托盘重新打开窗口会
    // new 出一个全新、空的 TeamStore 再 attach 上来；但 SyncClient 自己是
    // main.cpp 里的进程级单例，不会跟着重建，m_teamsWatermarkMs 还停在
    // 上一个 TeamStore 同步到的位置。不在这里清零的话，下一次 syncNow()
    // 会拿着这个"旧"水位线对这个全新的空 store 发增量 pull，命中跟
    // m_teamsWatermarkMs 类注释里描述的完全一样的问题(delta 拉不到已经
    // 同步过的团队，这个新 store 表现得像"团队没了")，只是触发路径从
    // "进程重启"变成了"这个进程里窗口被重新创建"。新 store 只要不是空指针
    // (解绑用 nullptr 调这个方法，不代表真的换了一个新 store)，一律当成
    // "全新、什么都没见过"处理，强制下一次 pull 是全量的。
    m_teamStore = store;
    if (store != nullptr) {
        m_teamsWatermarkMs = 0;
        // 光清零水位线还不够——m_autoSyncTimer 是进程级的，早在这个新窗口
        // 出现之前就已经在倒计时了(startAutoSyncTimer() 的 isActive() 保护
        // 不会重新掐表)，不主动 syncNow() 一下的话，这个全新的空 TeamStore
        // 要等到计时器下一次自然到点(最长接近 5 分钟)才会填上数据，用户
        // 眼里还是"团队暂时没了"。isLoggedIn() 判断 syncNow() 内部已经做了，
        // 未登录时这里调用是安全的空操作；m_teamStore 必须先赋值完再调，
        // 保证 performTeamsPull() 里的判空检查看到的已经是这个新指针。
        syncNow();
    }
}

void SyncClient::attachMessageStore(MessageStore *store)
{
    m_messageStore = store;
}

void SyncClient::setCategoryEnabled(const QString &categoryId, bool enabled)
{
    QSettings().setValue(categorySettingsKey(categoryId), enabled);
}

bool SyncClient::categoryEnabled(const QString &categoryId) const
{
    return QSettings().value(categorySettingsKey(categoryId), true).toBool();
}

void SyncClient::setConflictPolicy(const QString &policy)
{
    const QString normalized =
        (policy == QStringLiteral("cloud") || policy == QStringLiteral("local")) ? policy : QStringLiteral("ask");
    QSettings().setValue(QStringLiteral("sync/conflictPolicy"), normalized);
}

QString SyncClient::conflictPolicy() const
{
    const QString stored =
        QSettings().value(QStringLiteral("sync/conflictPolicy"), QStringLiteral("ask")).toString();
    return (stored == QStringLiteral("cloud") || stored == QStringLiteral("local")) ? stored : QStringLiteral("ask");
}

void SyncClient::refreshAccessToken(const std::function<void(RefreshOutcome outcome)> &onDone)
{
    if (m_refreshToken.isEmpty()) {
        onDone(RefreshOutcome::AuthRejected); // 压根没有 refresh token 可用，就是没登录过
        return;
    }
    const QJsonObject body{{QStringLiteral("refresh"), m_refreshToken}};
    QNetworkReply *reply = m_network->post(jsonRequest(QStringLiteral("/api/auth/token/refresh/")),
                                            QJsonDocument(body).toJson(QJsonDocument::Compact));
    connect(reply, &QNetworkReply::finished, this, [this, reply, onDone]() {
        reply->deleteLater();
        // 有没有收到 HTTP 响应(不管状态码是多少)是"连没连上服务器"的判据——
        // 跟 checkServerReachable() 用的同一个办法。连不上的话
        // HttpStatusCodeAttribute 压根不会有值，这时候 reply->error() 会是
        // ConnectionRefusedError/HostNotFoundError 之类，但这不代表 refresh
        // token 本身有问题，不能当场清掉，见 RefreshOutcome 声明处的注释。
        if (!reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).isValid()) {
            onDone(RefreshOutcome::NetworkError);
            return;
        }
        const QString access = readJsonObject(reply).value(QStringLiteral("access")).toString();
        if (access.isEmpty()) {
            onDone(RefreshOutcome::AuthRejected); // 服务端确实应答了，但拒绝了这个 refresh token
            return;
        }
        m_accessToken = access;
        onDone(RefreshOutcome::Success);
    });
}

void SyncClient::withAccessToken(AccessTokenCallback onReady,
                                 std::function<void(const QString &error)> onFailure, bool forceRefresh)
{
    if (m_refreshToken.isEmpty()) {
        if (onFailure)
            onFailure(tr("尚未登录"));
        return;
    }
    if (!forceRefresh && !m_accessToken.isEmpty()) {
        onReady(m_accessToken);
        return;
    }
    refreshAccessToken([this, onReady, onFailure](RefreshOutcome outcome) {
        if (outcome == RefreshOutcome::Success && !m_accessToken.isEmpty()) {
            onReady(m_accessToken);
            return;
        }
        if (outcome == RefreshOutcome::AuthRejected) {
            // refresh token 被服务端明确拒绝：登录态确实作废了，跟其它调用点
            // 一样走 handleAuthFailure()，行为保持一致。
            handleAuthFailure();
            if (onFailure)
                onFailure(tr("登录状态已失效，请重新登录"));
            return;
        }
        // NetworkError：只是暂时连不上，**不清登录态**（见 RefreshOutcome 的
        // 注释），下一次调用还有机会自己恢复。
        if (onFailure)
            onFailure(tr("连不上服务器"));
    });
}

void SyncClient::syncNow()
{
    if (m_syncInProgress)
        return; // 定时器跟手动"立即同步"撞一起——直接忽略，不排队
    if (!isLoggedIn())
        return;
    m_syncInProgress = true;
    m_pendingConflicts.clear();
    m_deviceRevokedHandled = false;
    emit syncStarted();
    sendDeviceHeartbeat();

    if (m_accessToken.isEmpty()) {
        refreshAccessToken([this](RefreshOutcome outcome) {
            if (outcome == RefreshOutcome::Success) {
                // 不是直接 performPull()：一轮同步的入口是 beginPullChain()
                // （先刷 /api/me/ 再进 pull 链），见那个函数的注释。
                beginPullChain();
                return;
            }
            m_syncInProgress = false;
            if (outcome == RefreshOutcome::AuthRejected)
                handleAuthFailure();
            else
                finishSync(false, tr("连不上服务器")); // NetworkError——不清登录状态，见 RefreshOutcome 的注释
        });
        return;
    }
    beginPullChain();
}

bool SyncClient::handleDeviceRevokedIfNeeded(QNetworkReply *reply)
{
    // 服务端在设备被撤销时对所有同步端点回 403 + {"detail":"device_revoked"}
    // (见 server/accounts/permissions.py)。认这个 detail 而不是光看 403——
    // 403 以后可能被别的权限规则用上，那时候不该都报成"设备被撤销"。
    if (reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() != 403)
        return false;
    const QByteArray body = reply->readAll();
    if (!body.contains("device_revoked"))
        return false;

    // 一轮同步里 pull/kb/teams 好几条请求会同时撞上 403，心跳那条也会独立
    // 报一次——只处理第一次，否则用户会连着看到好几条一样的提示，后面几条
    // 还可能是没翻译过的原始 errorString("... server replied: Forbidden")。
    if (m_deviceRevokedHandled)
        return true;
    m_deviceRevokedHandled = true;

    // 跟"登录状态失效"同一条路径：清 token、停自动同步、通知 UI 回到未登录。
    // 提示语不同——用户需要知道这是自己在账号管理页撤销的，不是 token 过期
    // 这种系统原因，否则重新登录之后又会被撤销，摸不着头脑。
    stopAutoSyncTimer();
    m_accessToken.clear();
    m_refreshToken.clear();
    m_credentials->remove(kRefreshTokenKey);
    finishSync(false, tr("这台设备已在账号管理页被撤销，请重新登录"));
    emit logoutFinished();
    return true;
}

void SyncClient::fetchSharedDocuments(const QString &scope, const QString &query, int page, JsonCallback callback)
{
    QUrlQuery params;
    if (!scope.isEmpty())
        params.addQueryItem(QStringLiteral("scope"), scope);
    if (!query.isEmpty())
        params.addQueryItem(QStringLiteral("q"), query);
    params.addQueryItem(QStringLiteral("page"), QString::number(qMax(1, page)));
    QString path = QStringLiteral("/api/kb/shared/");
    if (!params.isEmpty())
        path += QStringLiteral("?") + params.toString(QUrl::FullyEncoded);
    sharedRequest(path, false, std::move(callback));
}

void SyncClient::fetchSharedDocument(const QString &id, JsonCallback callback)
{
    sharedRequest(QStringLiteral("/api/kb/shared/%1/").arg(id), false, std::move(callback));
}

void SyncClient::copySharedDocument(const QString &id, JsonCallback callback)
{
    sharedRequest(QStringLiteral("/api/kb/shared/%1/copy/").arg(id), true, std::move(callback));
}

void SyncClient::sharedRequest(const QString &path, bool isPost, JsonCallback callback, bool isRetryAfterRefresh)
{
    apiRequest(path, isPost, QJsonObject(), std::move(callback), isRetryAfterRefresh,
               tr("这篇文档已经不可见了（可能已被删除，或你已退出对应团队）"));
}

void SyncClient::apiPost(const QString &path, const QJsonObject &body, JsonCallback callback)
{
    apiRequest(path, true, body, std::move(callback), false, tr("会话不存在或已结束"));
}

void SyncClient::apiGet(const QString &path, JsonCallback callback)
{
    apiRequest(path, false, QJsonObject(), std::move(callback), false, tr("会话不存在或已结束"));
}

void SyncClient::apiRequest(const QString &path, bool isPost, const QJsonObject &body, JsonCallback callback,
                            bool isRetryAfterRefresh, const QString &notFoundMessage)
{
    if (!isLoggedIn()) {
        callback(false, {}, tr("请先登录账号"));
        return;
    }
    if (m_accessToken.isEmpty()) {
        // 会话刚恢复、还没换到 access token 的时候会走到这里。先换一次再重试，
        // 不要直接报错——用户看到的会是"明明登录着却说没登录"。
        refreshAccessToken([this, path, isPost, body, callback, notFoundMessage](RefreshOutcome outcome) mutable {
            if (outcome == RefreshOutcome::Success) {
                apiRequest(path, isPost, body, std::move(callback), true, notFoundMessage);
                return;
            }
            if (outcome == RefreshOutcome::AuthRejected)
                handleAuthFailure();
            callback(false, {}, outcome == RefreshOutcome::AuthRejected ? tr("登录状态已失效，请重新登录")
                                                                        : tr("连不上服务器"));
        });
        return;
    }

    QNetworkRequest request = jsonRequest(path, m_accessToken);
    // GET 不带 body；POST 用调用方给的 JSON（没给就发空对象，跟以前一样）。
    const QByteArray postData = QJsonDocument(body).toJson(QJsonDocument::Compact);
    QNetworkReply *reply = isPost ? m_network->post(request, postData) : m_network->get(request);
    connect(reply, &QNetworkReply::finished, this,
            [this, reply, path, isPost, body, callback, isRetryAfterRefresh, notFoundMessage]() {
        reply->deleteLater();
        const int statusCode = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();

        // access token 过期——换一次再重试一遍，跟 performPull() 那边同样的
        // 处理，只重试一次避免死循环。
        if (statusCode == 401 && !isRetryAfterRefresh) {
            refreshAccessToken([this, path, isPost, body, callback, notFoundMessage](RefreshOutcome outcome) mutable {
                if (outcome == RefreshOutcome::Success) {
                    apiRequest(path, isPost, body, std::move(callback), true, notFoundMessage);
                    return;
                }
                if (outcome == RefreshOutcome::AuthRejected)
                    handleAuthFailure();
                callback(false, {}, outcome == RefreshOutcome::AuthRejected ? tr("登录状态已失效，请重新登录")
                                                                            : tr("连不上服务器"));
            });
            return;
        }
        if (handleDeviceRevokedIfNeeded(reply)) {
            callback(false, {}, tr("这台设备已在账号管理页被撤销，请重新登录"));
            return;
        }
        if (statusCode == 404) {
            // 服务端对"不存在"和"没权限"是同一个 404(故意的，见
            // knowledgebase/shared.py)，这里照样不区分。
            callback(false, {}, notFoundMessage);
            return;
        }
        if (reply->error() != QNetworkReply::NoError) {
            callback(false, {}, reply->errorString());
            return;
        }
        callback(true, readJsonObject(reply), QString());
    });
}

QString SyncClient::avatarCachePath() const
{
    // 跟数据库/知识库放一起(AppDataLocation)，而不是 CacheLocation——它确实
    // 是可以重新下载的缓存，但放缓存目录里会被系统清理工具随时删掉，而这个
    // 文件的作用正是"断网/刚启动时还能显示头像"，被清掉就失去意义了。
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
        + QStringLiteral("/avatar-cache.png");
}

void SyncClient::loadCachedAvatar()
{
    QPixmap cached;
    if (cached.load(avatarCachePath())) {
        m_avatar = cached;
        emit profileUpdated();
    }
}

void SyncClient::fetchAvatar(const QString &url)
{
    if (url.isEmpty()) {
        // 用户没设过头像，或者把头像删了——本地这份缓存也要清掉，否则界面上
        // 会一直显示一张已经不存在的旧头像。
        m_avatarUrl.clear();
        if (!m_avatar.isNull()) {
            m_avatar = QPixmap();
            QFile::remove(avatarCachePath());
            emit profileUpdated();
        }
        return;
    }

    QNetworkReply *reply = m_network->get(QNetworkRequest(QUrl(url)));
    connect(reply, &QNetworkReply::finished, this, [this, reply, url]() {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError)
            return; // 静默失败：头像拿不到就继续用首字母兜底，不打断任何主流程
        QPixmap pixmap;
        if (!pixmap.loadFromData(reply->readAll()))
            return;
        m_avatar = pixmap;
        m_avatarUrl = url;
        // 缓存一份到磁盘，下次启动先用它把头像显示出来，不用等网络。
        QDir().mkpath(QFileInfo(avatarCachePath()).absolutePath());
        m_avatar.save(avatarCachePath(), "PNG");
        emit profileUpdated();
    });
}

void SyncClient::sendDeviceHeartbeat()
{
    // 注册/刷新本机在服务端"已同步设备"列表里的条目。发出去就不管了——这只是
    // 给账号页看的元数据，失败不该让整条同步链失败，所以不接进 performPull()
    // 的回调链，就是一个 fire-and-forget。
    //
    // 唯一要处理的响应是 revoked=true：用户在网页账号页撤销了这台设备，本地
    // 必须清掉登录态，否则界面上还显示着已登录、每次同步却被 403 拒掉。
    if (m_accessToken.isEmpty())
        return; // 还没拿到 access token，这一轮跳过，下一轮同步再报

    QJsonObject payload;
    // QSysInfo::machineHostName() 是用户能认出来的名字("我的笔记本")；
    // prettyProductName() 给出 "Debian GNU/Linux 14" 这种可读串，不是
    // "linux" 这种没信息量的内核名。
    payload.insert(QStringLiteral("name"), QSysInfo::machineHostName());
    payload.insert(QStringLiteral("platform"), QSysInfo::prettyProductName());
    payload.insert(QStringLiteral("app_version"), QCoreApplication::applicationVersion());

    QNetworkReply *reply = m_network->post(jsonRequest(QStringLiteral("/api/devices/heartbeat/"), m_accessToken),
                                            QJsonDocument(payload).toJson(QJsonDocument::Compact));
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError)
            return;
        if (!readJsonObject(reply).value(QStringLiteral("revoked")).toBool())
            return;
        // 心跳这条不挂 DeviceNotRevoked(见服务端 DeviceHeartbeatView 的注释)，
        // 所以它是 200 + revoked=true，不是 403；但后续处理跟撞上 403 完全
        // 一样，走同一个入口，保证提示语和"只报一次"的行为一致。
        if (m_deviceRevokedHandled)
            return;
        m_deviceRevokedHandled = true;
        stopAutoSyncTimer();
        m_accessToken.clear();
        m_refreshToken.clear();
        m_credentials->remove(kRefreshTokenKey);
        finishSync(false, tr("这台设备已在账号管理页被撤销，请重新登录"));
        emit logoutFinished();
    });
}

void SyncClient::finishSync(bool ok, const QString &error)
{
    m_syncInProgress = false;
    // 失败原因同时进日志：界面上那句提示是给用户看的，用户来报"同步报错"时
    // 我们得能在日志里看到同一句话（各阶段的具体原因见各 perform*() 里的
    // failedReplyMessage() 与 qWarning）。
    if (!ok)
        qWarning() << "[sync] 一轮同步失败:" << error;
    // 冲突是"事后补确认"，不是同步过程中真的暂停——冲突条目在
    // performPush()/performKbPush()/performTeamsPush() 里已经按"云端版本
    // 覆盖本机"的既有逻辑处理完了(不管走哪个策略，这一步都不变)，这里只是
    // 决定"覆盖之后要不要再做点什么"："local" 策略自动把每一条都改回本机
    // (调 keepLocal()，内部会把本机原值用该 store 自己的 update 方法重新
    // 写回去，顺带把 updated_at 打成当前时间，下次 push 就轮到本机赢)；
    // "ask" 策略弹给 UI 层处理；"cloud" 策略(以及被合并掉的"按修改时间"，
    // 见 conflictPolicy() 声明处的注释)什么都不用做，云端版本已经是最终
    // 状态。三种情况都在这里统一分流，不需要在三处 performXPush() 里各自
    // 重复一遍策略判断。
    if (ok && !m_pendingConflicts.isEmpty()) {
        const QString policy = conflictPolicy();
        if (policy == QStringLiteral("local")) {
            for (const ConflictItem &item : m_pendingConflicts)
                item.keepLocal();
        } else if (policy == QStringLiteral("ask")) {
            emit conflictsPending(m_pendingConflicts);
        }
    }
    m_pendingConflicts.clear();
    emit syncFinished(ok, error);
}

void SyncClient::beginPullChain()
{
    // 一轮同步的入口：先把 /api/me/（昵称/头像/用户 id）刷一遍，再进 pull 链。
    // 昵称/头像是在**网页**账号管理页改的，以前只有登录/恢复会话那一次会拉，
    // 进程起来之后再也不拉——“改完网页、回到应用还是旧昵称/旧头像，必须重启
    // 应用”就是这么来的（用户反馈）。挂在这里之后，“立即同步”和 5 分钟一次的
    // 自动同步都会顺带刷新。
    // 同时这也保证了后面的 teams pull 用的是新鲜的用户 id——applyTeamsPayload()
    // 判断“这条 membership 是不是我自己”读的是 currentUserId()，所以登录路径
    // 上本来就必须“profile 先落地、再进 pull 链”，只是以前那个顺序写在
    // login()/restoreSession() 里，现在收紧到这一处。
    // fetchProfile() 成功、失败都会回调一次，所以断网也不会把链条卡住。
    fetchProfile([this]() { performPull(false); });
}

void SyncClient::performPull(bool isRetryAfterRefresh)
{
    // "账号与同步"页"连接与分组"分类开关——ProfileStore 是构造函数必传的
    // 参数，不像 kb/teams store 那样有"没 attach 就跳过"的天然判断，这里
    // 单独补一个：关掉就直接跳到下一段(知识库)，这一路完全不发请求。
    if (!categoryEnabled(QStringLiteral("connections"))) {
        performKbPull(false);
        return;
    }

    QUrl url(serverBaseUrl() + QStringLiteral("/api/sync/pull/"));
    QUrlQuery query;
    if (lastSyncedAt() > 0)
        query.addQueryItem(QStringLiteral("since"), epochMsToIso(lastSyncedAt()));
    url.setQuery(query);

    QNetworkRequest request = jsonRequest(QStringLiteral("/api/sync/pull/"), m_accessToken);
    request.setUrl(url);
    QNetworkReply *reply = m_network->get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply, isRetryAfterRefresh]() {
        reply->deleteLater();
        const int statusCode = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();

        if (statusCode == 401 && !isRetryAfterRefresh) {
            refreshAccessToken([this](RefreshOutcome outcome) {
                if (outcome == RefreshOutcome::Success) {
                    performPull(true);
                    return;
                }
                m_syncInProgress = false;
                if (outcome == RefreshOutcome::AuthRejected)
                    handleAuthFailure();
                else
                    finishSync(false, tr("连不上服务器"));
            });
            return;
        }
        if (handleDeviceRevokedIfNeeded(reply))
            return;
        if (reply->error() != QNetworkReply::NoError) {
            const QString message = failedReplyMessage(reply);
            qWarning() << "[sync] 连接与分组 pull 失败:" << message;
            finishSync(false, message);
            return;
        }

        const QJsonObject root = QJsonDocument::fromJson(reply->readAll()).object();
        // 水位线用服务端自己吐出来的 server_time，不用本地墙钟——两台设备
        // 时钟不同步的话，用本地时间当水位线可能会漏拉服务端在"本地时间"
        // 和"服务端真实时间"之间发生的变更(客户端时钟偏快的场景)。
        m_pendingWatermarkMs = isoToEpochMs(root.value(QStringLiteral("server_time")).toString());
        applyEntitiesPayload(root);
        performPush();
    });
}

void SyncClient::applyEntitiesPayload(const QJsonObject &payload)
{
    // 落地顺序：groups → tags → profiles，profiles 引用的 group/tag
    // server_id 要求这时候已经在本地有对应行(见 profilestore.h 的注释)。
    // groups/profiles 各自先"第一遍 upsert(自引用字段留空)"，再"第二遍
    // 回填 parent/jump_host"，应对同一批里父子一起是新建的情况。

    const QJsonArray groups = payload.value(QStringLiteral("groups")).toArray();
    QSet<QString> appliedGroupIds; // 第一遍真的落地了(没被本地 LWW 挡下)的那些，第二遍只处理这些
    for (const QJsonValue &v : groups) {
        const QJsonObject o = v.toObject();
        const bool deleted = !o.value(QStringLiteral("deleted_at")).isNull();
        const QString serverId = o.value(QStringLiteral("id")).toString();
        if (m_store->applyRemoteGroup(serverId, o.value(QStringLiteral("name")).toString(),
                                       isoToEpochMs(o.value(QStringLiteral("updated_at")).toString()), deleted))
            appliedGroupIds.insert(serverId);
    }
    for (const QJsonValue &v : groups) {
        const QJsonObject o = v.toObject();
        const QString serverId = o.value(QStringLiteral("id")).toString();
        if (!o.value(QStringLiteral("deleted_at")).isNull() || !appliedGroupIds.contains(serverId))
            continue;
        const QJsonValue parent = o.value(QStringLiteral("parent"));
        m_store->setGroupParentByServerId(serverId, parent.isNull() ? QString() : parent.toString());
    }

    const QJsonArray tags = payload.value(QStringLiteral("tags")).toArray();
    for (const QJsonValue &v : tags) {
        const QJsonObject o = v.toObject();
        const bool deleted = !o.value(QStringLiteral("deleted_at")).isNull();
        m_store->applyRemoteTag(o.value(QStringLiteral("id")).toString(), o.value(QStringLiteral("name")).toString(),
                                 isoToEpochMs(o.value(QStringLiteral("updated_at")).toString()), deleted);
    }

    const QJsonArray profiles = payload.value(QStringLiteral("profiles")).toArray();
    QSet<QString> appliedProfileIds;
    for (const QJsonValue &v : profiles) {
        const QJsonObject o = v.toObject();
        const bool deleted = !o.value(QStringLiteral("deleted_at")).isNull();
        ConnectionProfile p;
        p.serverId = o.value(QStringLiteral("id")).toString();
        p.name = o.value(QStringLiteral("name")).toString();
        p.protocol = connectionProtocolFromCode(o.value(QStringLiteral("protocol")).toString());
        p.host = o.value(QStringLiteral("host")).toString();
        p.port = static_cast<quint16>(o.value(QStringLiteral("port")).toInt());
        p.username = o.value(QStringLiteral("username")).toString();
        p.authMethod = sshAuthMethodFromCode(o.value(QStringLiteral("auth_method")).toString());
        p.privateKeyPath = o.value(QStringLiteral("private_key_path")).toString();
        p.favorite = o.value(QStringLiteral("favorite")).toBool();
        p.loginCommand = o.value(QStringLiteral("login_command")).toString();
        p.terminalColorScheme = o.value(QStringLiteral("terminal_color_scheme")).toString();
        p.protocolOptions = o.value(QStringLiteral("protocol_options")).toObject();
        p.updatedAt = isoToEpochMs(o.value(QStringLiteral("updated_at")).toString());

        const QJsonValue group = o.value(QStringLiteral("group"));
        QStringList tagServerIds;
        for (const QJsonValue &t : o.value(QStringLiteral("tags")).toArray())
            tagServerIds << t.toString();

        if (m_store->applyRemoteProfile(p, group.isNull() ? QString() : group.toString(), tagServerIds, deleted))
            appliedProfileIds.insert(p.serverId);
    }
    for (const QJsonValue &v : profiles) {
        const QJsonObject o = v.toObject();
        if (!o.value(QStringLiteral("deleted_at")).isNull() ||
            !appliedProfileIds.contains(o.value(QStringLiteral("id")).toString()))
            continue;
        const QJsonValue jumpHost = o.value(QStringLiteral("jump_host"));
        m_store->setProfileJumpHostByServerId(o.value(QStringLiteral("id")).toString(),
                                               jumpHost.isNull() ? QString() : jumpHost.toString());
    }
}

void SyncClient::performPush()
{
    const qint64 since = lastSyncedAt();
    const QVector<ConnectionGroup> groups = m_store->groupsChangedSince(since);
    const QVector<ConnectionTag> tags = m_store->tagsChangedSince(since);
    const QVector<ConnectionProfile> profiles = m_store->profilesChangedSince(since);
    const QVector<ProfileStore::SyncTombstone> tombstones = m_store->pendingTombstones();

    // 本地还没同步过(serverId 为空)的记录，这次要生成一个 wire UUID 带上去
    // ——changedSince() 已经保证"没有 serverId 的记录必定包含在这个结果集
    // 里"(首次同步 watermark 是 0；之后新建的记录 updated_at 必然晚于上次
    // 同步水位)，所以互相引用(比如父子分组一起新建)的另一方也在同一批里，
    // 能在这份映射里查到，不用担心引用到"还没决定 wire id"的记录。
    QHash<qint64, QString> newGroupServerIds, newTagServerIds, newProfileServerIds;
    for (const ConnectionGroup &g : groups)
        if (g.serverId.isEmpty())
            newGroupServerIds[g.id] = QUuid::createUuid().toString(QUuid::WithoutBraces);
    for (const ConnectionTag &t : tags)
        if (t.serverId.isEmpty())
            newTagServerIds[t.id] = QUuid::createUuid().toString(QUuid::WithoutBraces);
    for (const ConnectionProfile &p : profiles)
        if (p.serverId.isEmpty())
            newProfileServerIds[p.id] = QUuid::createUuid().toString(QUuid::WithoutBraces);

    auto resolveGroupServerId = [&](qint64 localId) -> QString {
        if (localId == 0)
            return QString();
        if (newGroupServerIds.contains(localId))
            return newGroupServerIds.value(localId);
        return m_store->groupServerId(localId);
    };
    auto resolveProfileServerId = [&](qint64 localId) -> QString {
        if (localId == 0)
            return QString();
        if (newProfileServerIds.contains(localId))
            return newProfileServerIds.value(localId);
        return m_store->profileServerId(localId);
    };
    auto resolveTagServerId = [&](qint64 localId) -> QString {
        if (localId == 0)
            return QString();
        if (newTagServerIds.contains(localId))
            return newTagServerIds.value(localId);
        return m_store->tagServerId(localId);
    };

    // wire id -> local id，push 响应回来后用它把服务端确认的信息(尤其是
    // 新分配的 serverId)写回本地对应的那一行。
    QHash<QString, qint64> groupWireIdToLocalId, tagWireIdToLocalId, profileWireIdToLocalId;

    QJsonArray groupsJson;
    for (const ConnectionGroup &g : groups) {
        const QString wireId = g.serverId.isEmpty() ? newGroupServerIds.value(g.id) : g.serverId;
        groupWireIdToLocalId[wireId] = g.id;
        QJsonObject o;
        o[QStringLiteral("id")] = wireId;
        o[QStringLiteral("name")] = g.name;
        o[QStringLiteral("updated_at")] = epochMsToIso(g.updatedAt);
        const QString parentServerId = resolveGroupServerId(g.parentId);
        if (!parentServerId.isEmpty())
            o[QStringLiteral("parent")] = parentServerId;
        groupsJson.append(o);
    }

    QJsonArray tagsJson;
    for (const ConnectionTag &t : tags) {
        const QString wireId = t.serverId.isEmpty() ? newTagServerIds.value(t.id) : t.serverId;
        tagWireIdToLocalId[wireId] = t.id;
        QJsonObject o;
        o[QStringLiteral("id")] = wireId;
        o[QStringLiteral("name")] = t.name;
        o[QStringLiteral("updated_at")] = epochMsToIso(t.updatedAt);
        tagsJson.append(o);
    }

    QJsonArray profilesJson;
    for (const ConnectionProfile &p : profiles) {
        const QString wireId = p.serverId.isEmpty() ? newProfileServerIds.value(p.id) : p.serverId;
        profileWireIdToLocalId[wireId] = p.id;
        QJsonObject o;
        o[QStringLiteral("id")] = wireId;
        o[QStringLiteral("name")] = p.name;
        o[QStringLiteral("protocol")] = connectionProtocolCode(p.protocol);
        o[QStringLiteral("host")] = p.host;
        o[QStringLiteral("port")] = p.port;
        o[QStringLiteral("username")] = p.username;
        o[QStringLiteral("auth_method")] = sshAuthMethodCode(p.authMethod);
        o[QStringLiteral("private_key_path")] = p.privateKeyPath;
        const QString groupServerId = resolveGroupServerId(p.groupId);
        if (!groupServerId.isEmpty())
            o[QStringLiteral("group")] = groupServerId;
        const QString jumpHostServerId = resolveProfileServerId(p.jumpHostId);
        if (!jumpHostServerId.isEmpty())
            o[QStringLiteral("jump_host")] = jumpHostServerId;
        QJsonArray tagIds;
        for (const QString &tagName : p.tags) {
            const QString tagServerId = resolveTagServerId(m_store->findTagIdByName(tagName));
            if (!tagServerId.isEmpty())
                tagIds.append(tagServerId);
        }
        o[QStringLiteral("tags")] = tagIds;
        o[QStringLiteral("favorite")] = p.favorite;
        o[QStringLiteral("login_command")] = p.loginCommand;
        o[QStringLiteral("terminal_color_scheme")] = p.terminalColorScheme;
        o[QStringLiteral("protocol_options")] = p.protocolOptions;
        o[QStringLiteral("updated_at")] = epochMsToIso(p.updatedAt);
        profilesJson.append(o);
    }

    // 墓碑——本地已经真删了的行，服务端那边要补一条"deleted_at 非空"的
    // upsert 才能软删+传播给其它设备；partial 更新，其它字段不用带全，
    // 也不进 groupWireIdToLocalId 这些映射(本地已经没有对应行了)。
    QStringList tombstoneServerIds;
    for (const ProfileStore::SyncTombstone &t : tombstones) {
        QJsonObject o;
        o[QStringLiteral("id")] = t.serverId;
        o[QStringLiteral("deleted_at")] = epochMsToIso(t.deletedAt);
        o[QStringLiteral("updated_at")] = epochMsToIso(t.deletedAt);
        tombstoneServerIds << t.serverId;
        if (t.entityType == QStringLiteral("group"))
            groupsJson.append(o);
        else if (t.entityType == QStringLiteral("tag"))
            tagsJson.append(o);
        else if (t.entityType == QStringLiteral("profile"))
            profilesJson.append(o);
    }

    QJsonObject body;
    body[QStringLiteral("groups")] = groupsJson;
    body[QStringLiteral("tags")] = tagsJson;
    body[QStringLiteral("profiles")] = profilesJson;

    QNetworkReply *reply = m_network->post(jsonRequest(QStringLiteral("/api/sync/push/"), m_accessToken),
                                            QJsonDocument(body).toJson(QJsonDocument::Compact));
    connect(reply, &QNetworkReply::finished, this,
            [this, reply, groupWireIdToLocalId, tagWireIdToLocalId, profileWireIdToLocalId, tombstoneServerIds]() {
                reply->deleteLater();
                if (reply->error() != QNetworkReply::NoError) {
                    const QString message = failedReplyMessage(reply);
                    qWarning() << "[sync] 连接与分组 push 失败:" << message;
                    finishSync(false, message);
                    return;
                }

                const QJsonObject root = QJsonDocument::fromJson(reply->readAll()).object();
                const QJsonObject applied = root.value(QStringLiteral("applied")).toObject();

                // 服务端给每条刚推上去的记录盖的 updated_at 是 push 这一刻的
                // 服务端时间，必然晚于这一轮开头 performPull() 记的 server_time
                // (pull 在 push 之前)——如果水位线只用 pull 那个时间点，这些
                // 刚推送成功的记录 updated_at 依然"晚于水位线"，账号面板"N 条
                // 待同步"会一直显示这几条没同步，明明已经成功推上去了。这里
                // 记一下这一批 applied 里最晚的 updated_at，跟 pull 的
                // server_time 取较晚的一个当水位线，见下面 setValue() 那行。
                qint64 maxAppliedUpdatedAtMs = 0;
                for (const QJsonValue &v : applied.value(QStringLiteral("groups")).toArray()) {
                    const QJsonObject o = v.toObject();
                    const qint64 localId = groupWireIdToLocalId.value(o.value(QStringLiteral("id")).toString(), 0);
                    const qint64 updatedAt = isoToEpochMs(o.value(QStringLiteral("updated_at")).toString());
                    if (localId != 0)
                        m_store->setGroupServerId(localId, o.value(QStringLiteral("id")).toString(), updatedAt);
                    maxAppliedUpdatedAtMs = qMax(maxAppliedUpdatedAtMs, updatedAt);
                }
                for (const QJsonValue &v : applied.value(QStringLiteral("tags")).toArray()) {
                    const QJsonObject o = v.toObject();
                    const qint64 localId = tagWireIdToLocalId.value(o.value(QStringLiteral("id")).toString(), 0);
                    const qint64 updatedAt = isoToEpochMs(o.value(QStringLiteral("updated_at")).toString());
                    if (localId != 0)
                        m_store->setTagServerId(localId, o.value(QStringLiteral("id")).toString(), updatedAt);
                    maxAppliedUpdatedAtMs = qMax(maxAppliedUpdatedAtMs, updatedAt);
                }
                for (const QJsonValue &v : applied.value(QStringLiteral("profiles")).toArray()) {
                    const QJsonObject o = v.toObject();
                    const qint64 localId = profileWireIdToLocalId.value(o.value(QStringLiteral("id")).toString(), 0);
                    const qint64 updatedAt = isoToEpochMs(o.value(QStringLiteral("updated_at")).toString());
                    if (localId != 0)
                        m_store->setProfileServerId(localId, o.value(QStringLiteral("id")).toString(), updatedAt);
                    maxAppliedUpdatedAtMs = qMax(maxAppliedUpdatedAtMs, updatedAt);
                }

                // rejected——服务端明确拒收的条目。当前只有一种情况：这条记录的
                // UUID 在服务端属于**别的账号**（本机换过账号，本地还留着上一个
                // 账号分配的那个 id）。以前这种碰撞会撞服务端主键、整个请求回
                // 500——客户端只看到"HTTP 500"，待同步计数永远清不掉，而且同一轮
                // 里排在连接后面的知识库/团队那几段全都不会执行。
                //
                // 服务端现在把这种条目丢进 rejected（见 server/sync/api.py 的
                // SyncPushView 注释）。这里要做的自愈：把本地这条的 server_id
                // 清掉——下一轮 push 就会把它当新记录、生成一个全新的 UUID 推上去
                // （服务端那条属于别的账号的记录一个字都不动）。
                const QJsonObject rejected = root.value(QStringLiteral("rejected")).toObject();
                const auto forgetRejected = [this](const QJsonObject &rej, const QString &kind,
                                                   const QString &entityType) {
                    for (const QJsonValue &v : rej.value(kind).toArray()) {
                        const QJsonObject o = v.toObject();
                        const QString rejectedId = o.value(QStringLiteral("id")).toString();
                        if (m_store->forgetServerId(entityType, rejectedId, m_pendingWatermarkMs))
                            qWarning().noquote()
                                << QStringLiteral("[sync] 服务端拒收了一条 %1 记录(这个 id 属于别的账号)，"
                                                  "已清掉本地 server_id，下一轮会以新 UUID 重推: %2 %3")
                                       .arg(kind, rejectedId,
                                            o.value(QStringLiteral("reason")).toString());
                    }
                };
                forgetRejected(rejected, QStringLiteral("profiles"), QStringLiteral("profile"));
                forgetRejected(rejected, QStringLiteral("groups"), QStringLiteral("group"));
                forgetRejected(rejected, QStringLiteral("tags"), QStringLiteral("tag"));

                const QJsonObject conflicts = root.value(QStringLiteral("conflicts")).toObject();
                // 冲突快照——只做"连接"这一级(profiles)，不做分组/标签：
                // ProfileStore 没有按 id 查单条分组/标签的方法(只有
                // listGroups()/listTags()，标签甚至只是 QStringList，没有
                // 独立的 update 方法)，工程量跟收益不成比例，分组/标签的
                // 冲突继续走原来的"服务端版本静默覆盖"，不进冲突对话框。
                for (const QJsonValue &v : conflicts.value(QStringLiteral("profiles")).toArray()) {
                    const QJsonObject o = v.toObject();
                    const QString serverId = o.value(QStringLiteral("id")).toString();
                    const qint64 localId = m_store->findProfileIdByServerId(serverId);
                    if (localId == 0)
                        continue; // 本地已经没有这条了，没什么好"改回"的
                    const auto local = m_store->findProfile(localId);
                    if (!local)
                        continue;
                    const ConnectionProfile snapshot = *local;
                    m_pendingConflicts.append(ConflictItem{
                        tr("连接"), snapshot.name,
                        QStringLiteral("%1:%2").arg(snapshot.host).arg(snapshot.port),
                        QStringLiteral("%1:%2")
                            .arg(o.value(QStringLiteral("host")).toString())
                            .arg(o.value(QStringLiteral("port")).toInt()),
                        [this, snapshot]() { m_store->updateProfile(snapshot); }});
                }
                applyEntitiesPayload(conflicts); // 不变——冲突依旧立刻用服务端版本覆盖

                m_store->clearTombstones(tombstoneServerIds);
                // 水位线基准用 performPull() 里记的服务端 server_time(不用
                // 本地墙钟，见那边的注释)，但如果这一轮 push 真的成功推送过
                // 东西，取较晚的一个——理由见上面 maxAppliedUpdatedAtMs 的
                // 注释。
                QSettings().setValue(QStringLiteral("sync/lastSyncedAt"),
                                      qMax(m_pendingWatermarkMs, maxAppliedUpdatedAtMs));

                // profiles 这一段做完，继续知识库 → 团队/消息，见类头注释——
                // syncNow() 现在是一条更长的链，finishSync() 只在链的最后调。
                performKbPull(false);
            });
}

// ============================================================
// 知识库同步(Phase 8c)
// ============================================================

void SyncClient::performKbPull(bool isRetryAfterRefresh)
{
    m_kbDeleteRetries = 0;
    if (!m_kbStore || !categoryEnabled(QStringLiteral("kb"))) {
        performTeamsPull(false);
        return;
    }

    QUrl url(serverBaseUrl() + QStringLiteral("/api/kb/pull/"));
    QUrlQuery query;
    if (kbLastSyncedAt() > 0)
        query.addQueryItem(QStringLiteral("since"), epochMsToIso(kbLastSyncedAt()));
    url.setQuery(query);

    QNetworkRequest request = jsonRequest(QStringLiteral("/api/kb/pull/"), m_accessToken);
    request.setUrl(url);
    QNetworkReply *reply = m_network->get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply, isRetryAfterRefresh]() {
        reply->deleteLater();
        const int statusCode = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();

        if (statusCode == 401 && !isRetryAfterRefresh) {
            refreshAccessToken([this](RefreshOutcome outcome) {
                if (outcome == RefreshOutcome::Success) {
                    performKbPull(true);
                    return;
                }
                m_syncInProgress = false;
                if (outcome == RefreshOutcome::AuthRejected)
                    handleAuthFailure();
                else
                    finishSync(false, tr("连不上服务器"));
            });
            return;
        }
        if (handleDeviceRevokedIfNeeded(reply))
            return;
        if (reply->error() != QNetworkReply::NoError) {
            const QString message = failedReplyMessage(reply);
            qWarning() << "[sync] 知识库 pull 失败:" << message;
            finishSync(false, message);
            return;
        }

        const QJsonObject root = QJsonDocument::fromJson(reply->readAll()).object();
        m_pendingKbWatermarkMs = isoToEpochMs(root.value(QStringLiteral("server_time")).toString());
        applyKbDocumentsPayload(root.value(QStringLiteral("documents")).toArray());
        // 附件元数据先存起来，文档 push 完(确认每篇文档都有 serverId)之后
        // 的附件同步阶段才用得上，见 performKbAttachmentSync()。
        m_pendingKbAttachmentsMeta = root.value(QStringLiteral("attachments")).toArray();
        performKbPush();
    });
}

void SyncClient::applyKbDocumentsPayload(const QJsonArray &documents)
{
    // 这一批里真的落地了至少一篇才通知界面——不然每 5 分钟一轮的自动同步会
    // 白白重建一次文档列表，把用户正在看的选中态/滚动位置顶掉。见
    // KbDocumentStore::notifyRemoteChangesApplied() 的注释。
    bool anyApplied = false;
    for (const QJsonValue &v : documents) {
        const QJsonObject o = v.toObject();
        const bool deleted = !o.value(QStringLiteral("deleted_at")).isNull();
        KbDocument remote;
        remote.id = o.value(QStringLiteral("id")).toString();
        remote.title = o.value(QStringLiteral("title")).toString();
        remote.categoryPath = o.value(QStringLiteral("category_path")).toString();
        for (const QJsonValue &t : o.value(QStringLiteral("tags")).toArray())
            remote.tags << t.toString();
        remote.shareScope = kbShareScopeFromCode(o.value(QStringLiteral("share_scope")).toString());
        const QJsonValue sharedTeam = o.value(QStringLiteral("shared_team"));
        remote.sharedTeamId = sharedTeam.isNull() ? QString() : sharedTeam.toString();
        remote.sharedEditable = o.value(QStringLiteral("shared_editable")).toBool();
        remote.updatedAt = isoToEpochMs(o.value(QStringLiteral("updated_at")).toString());
        const QString body = o.value(QStringLiteral("body")).toString();
        if (m_kbStore->applyRemoteDocument(remote, body, deleted))
            anyApplied = true;
    }
    // 整批落地完再发一次变更信号，让文档列表/分类面板/左栏知识库角标跟着刷新
    // （跟 ProfileStore 不同，ProfileStore 根本不是 QObject，连接列表由
    // ConnectionManagerView 自己在 syncFinished 里重载，见那边的注释）。
    if (anyApplied)
        m_kbStore->notifyRemoteChangesApplied();
}

void SyncClient::performKbPush()
{
    const qint64 since = kbLastSyncedAt();
    const QVector<KbDocument> docs = m_kbStore->documentsChangedSince(since);
    const QVector<KbDocumentStore::KbTombstone> tombstones = m_kbStore->pendingTombstones();

    QJsonArray documentsJson;
    for (const KbDocument &d : docs) {
        QJsonObject o;
        o[QStringLiteral("id")] = d.id;
        o[QStringLiteral("title")] = d.title;
        o[QStringLiteral("body")] = m_kbStore->loadBody(d.id);
        o[QStringLiteral("category_path")] = d.categoryPath;
        o[QStringLiteral("tags")] = QJsonArray::fromStringList(d.tags);
        // shared_team **只在共享范围真的是"团队"时才传**。
        //
        // 之前这里只看 UUID 格式合不合法，不看 scope——于是一篇"仅自己"或
        // "公开共享"的文档只要 sharedTeamId 字段里还留着个格式合法的旧值，
        // 就会把它一起传上去。服务端的 shared_team 是外键，那个团队在这台
        // 服务器上不存在(比如换过服务器、或者团队已解散)就直接 400，而 400
        // 是整批拒绝——**一篇这样的文档会把整个知识库同步永久卡死**。
        // 实测就是这么坏的：一篇 scope=private 但带着旧服务器团队 id 的文档，
        // 让 /api/kb/push 一直 400，kbLastSyncedAt 从来没提交过。
        //
        // 顺带保留原来那层防御：sharedTeamId 早年(Phase 9 团队还是纯内存模拟
        // 数据时)可能存过 "team-ops1" 这种假 id，不是合法 UUID；这种数据即使
        // scope 是 Team 也传不上去，当作没设过团队共享处理。
        const bool hasValidTeamId = !d.sharedTeamId.isEmpty() && !QUuid::fromString(d.sharedTeamId).isNull();
        const bool isTeamShare = d.shareScope == KbShareScope::Team && hasValidTeamId;
        o[QStringLiteral("share_scope")] =
            kbShareScopeCode(d.shareScope == KbShareScope::Team && !hasValidTeamId ? KbShareScope::Private
                                                                                     : d.shareScope);
        if (isTeamShare)
            o[QStringLiteral("shared_team")] = d.sharedTeamId;
        o[QStringLiteral("shared_editable")] = d.sharedEditable;
        o[QStringLiteral("updated_at")] = epochMsToIso(d.updatedAt);
        documentsJson.append(o);
    }
    QStringList tombstoneIds;
    for (const KbDocumentStore::KbTombstone &t : tombstones) {
        QJsonObject o;
        o[QStringLiteral("id")] = t.id;
        o[QStringLiteral("deleted_at")] = epochMsToIso(t.deletedAt);
        o[QStringLiteral("updated_at")] = epochMsToIso(t.deletedAt);
        documentsJson.append(o);
        tombstoneIds << t.id;
    }

    QJsonObject body;
    body[QStringLiteral("documents")] = documentsJson;

    QNetworkReply *reply = m_network->post(jsonRequest(QStringLiteral("/api/kb/push/"), m_accessToken),
                                            QJsonDocument(body).toJson(QJsonDocument::Compact));
    connect(reply, &QNetworkReply::finished, this, [this, reply, tombstoneIds]() {
        reply->deleteLater();
        if (handleDeviceRevokedIfNeeded(reply))
            return;
        if (reply->error() != QNetworkReply::NoError) {
            const QString message = failedReplyMessage(reply);
            qWarning() << "[sync] 知识库 push 失败:" << message;
            finishSync(false, message);
            return;
        }

        const QJsonObject root = QJsonDocument::fromJson(reply->readAll()).object();
        const QJsonObject applied = root.value(QStringLiteral("applied")).toObject();
        // 只有服务端真的 applied 了的墓碑才能清：之前是无条件 clearTombstones()，
        // 删除和云端版本冲突时墓碑也被清掉，删除意图彻底丢失——之后再也不会
        // 重试，用户看到的就是"怎么都删不掉"。
        QSet<QString> appliedIds;
        for (const QJsonValue &v : applied.value(QStringLiteral("documents")).toArray()) {
            const QJsonObject o = v.toObject();
            const QString appliedId = o.value(QStringLiteral("id")).toString();
            appliedIds.insert(appliedId);
            m_kbStore->markDocumentSynced(appliedId, isoToEpochMs(o.value(QStringLiteral("updated_at")).toString()));
        }

        // rejected.documents——服务端明确拒收的文档(它的 id 在服务端属于别的账号，
        // 本机换过账号时会出现)。这里**没法像连接那样自愈**：文档的 id 同时就是
        // 服务端主键、本地 sidecar 名和正文文件名(<id>.md)，换一个 id 等于把这篇
        // 文档在本机重建一遍，风险比收益大。所以先只把它记进日志——用户至少能从
        // 日志里看出"这篇文档没同步上去"而不是只看到一个"同步失败"。
        for (const QJsonValue &v : root.value(QStringLiteral("rejected")).toObject()
                                          .value(QStringLiteral("documents")).toArray()) {
            const QJsonObject o = v.toObject();
            const QString rejectedId = o.value(QStringLiteral("id")).toString();
            // 同一个 id 每轮都会重试(见 documentsChangedSince() 里 unsynced() 那
            // 一条)，但日志只打一次——否则每 5 分钟一条，用户来报问题时日志里
            // 全是这四行，别的原因全被淹掉。
            if (m_warnedRejectedKbDocIds.contains(rejectedId))
                continue;
            m_warnedRejectedKbDocIds.insert(rejectedId);
            qWarning().noquote()
                << QStringLiteral("[sync] 知识库文档被服务端拒收(这个 id 属于别的账号)，这条不会同步上去: %1 %2")
                       .arg(rejectedId, o.value(QStringLiteral("reason")).toString());
        }

        const QJsonArray kbConflicts = root.value(QStringLiteral("conflicts")).toObject().value(QStringLiteral("documents")).toArray();
        bool retryDeletions = false;
        if (!kbConflicts.isEmpty()) {
            // listDocuments() 而不是直接查 sidecar——KbDocumentStore 的
            // readSidecar() 是私有方法，SyncClient 只能通过公开的
            // listDocuments()/loadBody() 拿到覆盖前的本机快照。
            const QVector<KbDocument> localDocs = m_kbStore->listDocuments();
            for (const QJsonValue &v : kbConflicts) {
                const QJsonObject o = v.toObject();
                const QString id = o.value(QStringLiteral("id")).toString();

                // 这条冲突是"删除墓碑 vs 云端更新的文档"。本地已经没有这篇了，
                // 弹"保留云端/保留本地"没有意义（两个选项都不会删）。把墓碑
                // 顶到云端时间之后，让下一轮 push 里的删除赢，并立刻重推一次。
                if (m_kbStore->pendingTombstoneTime(id) >= 0) {
                    const qint64 remoteUpdatedAt = isoToEpochMs(o.value(QStringLiteral("updated_at")).toString());
                    const qint64 atLeast = qMax(QDateTime::currentMSecsSinceEpoch(), remoteUpdatedAt + 1000);
                    m_kbStore->bumpTombstone(id, atLeast);
                    retryDeletions = true;
                    continue;
                }

                auto it = std::find_if(localDocs.begin(), localDocs.end(),
                                        [&id](const KbDocument &d) { return d.id == id; });
                if (it == localDocs.end())
                    continue;
                const KbDocument snapshot = *it;
                const QString snapshotBody = m_kbStore->loadBody(id);
                m_pendingConflicts.append(ConflictItem{
                    tr("知识库文档"), snapshot.title,
                    tr("%1 字").arg(snapshotBody.size()),
                    tr("云端已更新"),
                    [this, snapshot, snapshotBody]() {
                        m_kbStore->updateMetadata(snapshot.id, snapshot);
                        m_kbStore->saveBody(snapshot.id, snapshotBody);
                    }});
            }
        }
        // 冲突里带回来的云端文档同样走"有墓碑就挡住"的逻辑（见
        // KbDocumentStore::applyRemoteDocument），不会把删掉的文档复活。
        applyKbDocumentsPayload(kbConflicts);

        // 只清"服务端真的删掉了"的墓碑；冲突/被拒的留着下一轮继续。
        QStringList appliedTombstoneIds;
        for (const QString &id : tombstoneIds) {
            if (appliedIds.contains(id))
                appliedTombstoneIds << id;
        }
        m_kbStore->clearTombstones(appliedTombstoneIds);

        if (retryDeletions && m_kbDeleteRetries < 3) {
            ++m_kbDeleteRetries;
            // 稍等一下再推：这一轮剩下的收尾（水位线/附件）先跑完，避免两个
            // push 请求叠在一起。最多重试 3 次，防止对端持续更新时打转。
            QTimer::singleShot(300, this, &SyncClient::performKbPush);
        }
        QSettings().setValue(QStringLiteral("sync/kbLastSyncedAt"), m_pendingKbWatermarkMs);

        performKbAttachmentSync();
    });
}

void SyncClient::performKbAttachmentSync()
{
    struct UploadTask
    {
        QString docId;
        QString filename;
    };
    struct DownloadTask
    {
        QString attachmentId;
        QString docId;
        QString filename;
        qint64 updatedAt = 0;
    };

    QVector<UploadTask> uploads;
    for (const KbDocument &doc : m_kbStore->listDocuments()) {
        // 没同步过的文档服务端还不认识这个 id，attachments/upload/ 会
        // 404(见 KbAttachmentUploadView 的 document lookup)——这篇文档的
        // 附件留到它自己先同步过之后的下一轮再传。
        if (doc.serverId.isEmpty())
            continue;
        for (const QString &filename : m_kbStore->attachmentFilesOnDisk(doc.id)) {
            bool uploaded = false;
            for (const KbAttachmentRef &ref : doc.attachments) {
                if (ref.filename == filename && !ref.serverId.isEmpty()) {
                    uploaded = true;
                    break;
                }
            }
            if (!uploaded)
                uploads << UploadTask{doc.id, filename};
        }
    }

    QVector<DownloadTask> downloads;
    for (const QJsonValue &v : std::as_const(m_pendingKbAttachmentsMeta)) {
        const QJsonObject o = v.toObject();
        if (!o.value(QStringLiteral("deleted_at")).isNull())
            continue; // 已删除的附件这一轮不做本地清理，见计划文档"这轮不做"
        const QString docId = o.value(QStringLiteral("document")).toString();
        const QString filename = o.value(QStringLiteral("filename")).toString();
        const QString attachmentId = o.value(QStringLiteral("id")).toString();
        if (docId.isEmpty() || filename.isEmpty())
            continue;
        const QString localPath = m_kbStore->attachmentsDirFor(docId) + QLatin1Char('/') + filename;
        if (!QFile::exists(localPath)) {
            downloads << DownloadTask{attachmentId, docId, filename,
                                       isoToEpochMs(o.value(QStringLiteral("updated_at")).toString())};
        }
    }

    const int total = uploads.size() + downloads.size();
    if (total == 0) {
        performTeamsPull(false);
        return;
    }

    // "先用最直接的整批拉齐"(见计划文档)——全部并发发出去，一个共享计数器
    // 数完成数，不管每一个单独成功与否，全部有了结果(成功或失败)之后才
    // 继续下一段；不做队列/节流/重试。
    auto remaining = QSharedPointer<int>::create(total);
    auto advance = [this, remaining]() {
        if (--(*remaining) <= 0)
            performTeamsPull(false);
    };

    for (const UploadTask &task : uploads) {
        auto *file = new QFile(m_kbStore->attachmentsDirFor(task.docId) + QLatin1Char('/') + task.filename);
        if (!file->open(QIODevice::ReadOnly)) {
            delete file;
            advance();
            continue;
        }

        auto *multiPart = new QHttpMultiPart(QHttpMultiPart::FormDataType);

        QHttpPart documentPart;
        documentPart.setHeader(QNetworkRequest::ContentDispositionHeader,
                                QVariant(QStringLiteral("form-data; name=\"document\"")));
        documentPart.setBody(task.docId.toUtf8());
        multiPart->append(documentPart);

        QHttpPart filenamePart;
        filenamePart.setHeader(QNetworkRequest::ContentDispositionHeader,
                                QVariant(QStringLiteral("form-data; name=\"filename\"")));
        filenamePart.setBody(task.filename.toUtf8());
        multiPart->append(filenamePart);

        QHttpPart filePart;
        filePart.setHeader(
            QNetworkRequest::ContentDispositionHeader,
            QVariant(QStringLiteral("form-data; name=\"file\"; filename=\"%1\"").arg(task.filename)));
        filePart.setBodyDevice(file);
        file->setParent(multiPart);
        multiPart->append(filePart);

        QNetworkRequest request(
            QUrl(serverBaseUrl() + QStringLiteral("/api/kb/attachments/upload/")));
        request.setRawHeader("Authorization", "Bearer " + m_accessToken.toUtf8());
        QNetworkReply *reply = m_network->post(request, multiPart);
        multiPart->setParent(reply);
        connect(reply, &QNetworkReply::finished, this, [this, reply, task, advance]() {
            reply->deleteLater();
            if (reply->error() == QNetworkReply::NoError) {
                const QJsonObject o = QJsonDocument::fromJson(reply->readAll()).object();
                const QString serverId = o.value(QStringLiteral("id")).toString();
                if (!serverId.isEmpty()) {
                    KbAttachmentRef ref;
                    ref.filename = task.filename;
                    ref.serverId = serverId;
                    ref.updatedAt = isoToEpochMs(o.value(QStringLiteral("updated_at")).toString());
                    m_kbStore->setAttachmentRef(task.docId, ref);
                }
            } else {
                qWarning() << "KB 附件上传失败：" << task.docId << task.filename << reply->errorString();
            }
            advance();
        });
    }

    for (const DownloadTask &task : downloads) {
        QNetworkRequest request(QUrl(serverBaseUrl() +
                                      QStringLiteral("/api/kb/attachments/%1/download/").arg(task.attachmentId)));
        request.setRawHeader("Authorization", "Bearer " + m_accessToken.toUtf8());
        QNetworkReply *reply = m_network->get(request);
        connect(reply, &QNetworkReply::finished, this, [this, reply, task, advance]() {
            reply->deleteLater();
            if (reply->error() == QNetworkReply::NoError) {
                const QByteArray data = reply->readAll();
                QDir().mkpath(m_kbStore->attachmentsDirFor(task.docId));
                QFile out(m_kbStore->attachmentsDirFor(task.docId) + QLatin1Char('/') + task.filename);
                if (out.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                    out.write(data);
                    out.close();
                    KbAttachmentRef ref;
                    ref.filename = task.filename;
                    ref.serverId = task.attachmentId;
                    ref.updatedAt = task.updatedAt;
                    m_kbStore->setAttachmentRef(task.docId, ref);
                }
            } else {
                qWarning() << "KB 附件下载失败：" << task.docId << task.filename << reply->errorString();
            }
            advance();
        });
    }
}

// ============================================================
// 团队/消息同步(Phase 8c)
// ============================================================

void SyncClient::performTeamsPull(bool isRetryAfterRefresh)
{
    if (!m_teamStore || !categoryEnabled(QStringLiteral("teams"))) {
        finishSync(true, QString());
        return;
    }

    QUrl url(serverBaseUrl() + QStringLiteral("/api/teams/pull/"));
    QUrlQuery query;
    if (m_teamsWatermarkMs > 0)
        query.addQueryItem(QStringLiteral("since"), epochMsToIso(m_teamsWatermarkMs));
    url.setQuery(query);

    QNetworkRequest request = jsonRequest(QStringLiteral("/api/teams/pull/"), m_accessToken);
    request.setUrl(url);
    QNetworkReply *reply = m_network->get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply, isRetryAfterRefresh]() {
        reply->deleteLater();
        const int statusCode = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();

        if (statusCode == 401 && !isRetryAfterRefresh) {
            refreshAccessToken([this](RefreshOutcome outcome) {
                if (outcome == RefreshOutcome::Success) {
                    performTeamsPull(true);
                    return;
                }
                m_syncInProgress = false;
                if (outcome == RefreshOutcome::AuthRejected)
                    handleAuthFailure();
                else
                    finishSync(false, tr("连不上服务器"));
            });
            return;
        }
        if (handleDeviceRevokedIfNeeded(reply))
            return;
        if (reply->error() != QNetworkReply::NoError) {
            const QString message = failedReplyMessage(reply);
            qWarning() << "[sync] 团队与消息 pull 失败:" << message;
            finishSync(false, message);
            return;
        }

        const QJsonObject root = QJsonDocument::fromJson(reply->readAll()).object();
        m_pendingTeamsWatermarkMs = isoToEpochMs(root.value(QStringLiteral("server_time")).toString());
        applyTeamsPayload(root);
        performTeamsPush();
    });
}

void SyncClient::applyTeamsPayload(const QJsonObject &payload)
{
    // 落地顺序：teams → memberships → messages。memberships 引用的
    // team——TeamsPullView 的 queryset 保证"我所在团队的全部成员关系"跟
    // "我相关的团队"是同一个条件(见 server/teams/api.py 的注释)，所以这一批
    // 里 memberships 引用的 team 必定也在同一批 teams 里(或者本地此前已经
    // 落地过)，不需要像 profile 同步里 group/profile 那样分两遍处理。
    const QJsonArray teams = payload.value(QStringLiteral("teams")).toArray();
    // 这一批里真的落地了至少一条才通知界面——理由同 applyKbDocumentsPayload()：
    // 每 5 分钟一轮的自动同步不该白白重建一次列表。
    bool teamsApplied = false;
    for (const QJsonValue &v : teams) {
        const QJsonObject o = v.toObject();
        const bool deleted = !o.value(QStringLiteral("deleted_at")).isNull();
        Team remote;
        remote.id = o.value(QStringLiteral("id")).toString();
        remote.name = o.value(QStringLiteral("name")).toString();
        remote.org = o.value(QStringLiteral("org")).toString();
        remote.description = o.value(QStringLiteral("description")).toString();
        remote.requiresApproval = o.value(QStringLiteral("requires_approval")).toBool();
        remote.createdAt = isoToEpochMs(o.value(QStringLiteral("created_at")).toString());
        remote.updatedAt = isoToEpochMs(o.value(QStringLiteral("updated_at")).toString());
        if (m_teamStore->applyRemoteTeam(remote, deleted))
            teamsApplied = true;
    }

    const QJsonArray memberships = payload.value(QStringLiteral("memberships")).toArray();
    for (const QJsonValue &v : memberships) {
        const QJsonObject o = v.toObject();
        const bool deleted = !o.value(QStringLiteral("deleted_at")).isNull();
        const QString teamId = o.value(QStringLiteral("team")).toString();

        TeamMember remote;
        remote.id = o.value(QStringLiteral("id")).toString();
        remote.teamId = teamId;
        remote.role = teamRoleFromCode(o.value(QStringLiteral("role")).toString());
        remote.status = memberStatusFromCode(o.value(QStringLiteral("status")).toString());
        remote.inviteEmail = o.value(QStringLiteral("invite_email")).toString();
        const QJsonValue userVal = o.value(QStringLiteral("user"));
        remote.userId = userVal.isNull() ? 0 : userVal.toVariant().toInt();
        const QJsonValue joinedAtVal = o.value(QStringLiteral("joined_at"));
        remote.joinedAt = joinedAtVal.isNull() ? 0 : isoToEpochMs(joinedAtVal.toString());
        remote.updatedAt = isoToEpochMs(o.value(QStringLiteral("updated_at")).toString());

        // 服务端的 TeamMembership 同时给了 "user 的数字 id" 与 (新增的)
        // user_email/user_nickname——后面这两个才是能显示给用户看的东西。
        // 优先级：user_email/user_nickname > invite_email（对方还没注册时
        // 服务端存的那个邮箱）。**不要拿 invite_email 当唯一来源**：对方一旦
        // 被解析成真实用户，服务端会把它清空，那时这一行就彻底没名字了。
        const bool isMe = (m_userId != 0 && remote.userId == m_userId);
        const QString remoteEmail = o.value(QStringLiteral("user_email")).toString();
        const QString remoteNickname = o.value(QStringLiteral("user_nickname")).toString();
        if (isMe) {
            remote.email = m_email;
            remote.name = m_nickname.isEmpty() ? m_email : m_nickname;
        } else {
            remote.email = remoteEmail.isEmpty() ? remote.inviteEmail : remoteEmail;
            remote.name = remoteNickname;
        }

        const bool applied = m_teamStore->applyRemoteMembership(teamId, remote, deleted);
        if (applied)
            teamsApplied = true;

        // 见 messages/messagestore.h 类注释：服务端这一轮没有跨用户 Message
        // 投递能力，"你被邀请加入了 XX 团队"这条通知靠这里从刚落地的
        // membership 状态兜底合成，只对"确认是我自己、状态还是待接受"的行
        // 触发，且 ensureInviteMessage() 内部按 membershipId 派生的确定性
        // id 天然去重，不会每次 sync 都合成一条新的。
        if (applied && !deleted && isMe && remote.status == MemberStatus::PendingInvite && m_messageStore) {
            const std::optional<Team> team = m_teamStore->findTeam(teamId);
            m_messageStore->ensureInviteMessage(teamId, team ? team->name : QString(), remote.id);
        }
    }

    const QJsonArray messages = payload.value(QStringLiteral("messages")).toArray();
    bool messagesApplied = false;
    for (const QJsonValue &v : messages) {
        const QJsonObject o = v.toObject();
        const bool deleted = !o.value(QStringLiteral("deleted_at")).isNull();
        Message remote;
        remote.id = o.value(QStringLiteral("id")).toString();
        remote.category = messageCategoryFromCode(o.value(QStringLiteral("category")).toString());
        remote.title = o.value(QStringLiteral("title")).toString();
        remote.body = o.value(QStringLiteral("body")).toString();
        const QJsonValue teamVal = o.value(QStringLiteral("team"));
        remote.teamId = teamVal.isNull() ? QString() : teamVal.toString();
        remote.read = o.value(QStringLiteral("read")).toBool();
        remote.resolved = o.value(QStringLiteral("resolved")).toBool();
        remote.resolutionText = o.value(QStringLiteral("resolution_text")).toString();
        remote.timestamp = isoToEpochMs(o.value(QStringLiteral("created_at")).toString());
        remote.updatedAt = isoToEpochMs(o.value(QStringLiteral("updated_at")).toString());
        if (m_messageStore && m_messageStore->applyRemoteMessage(remote, deleted))
            messagesApplied = true;
    }

    // 整批落地完再发信号：团队列表/成员表听 teamsChanged()，消息中心列表与
    // 左栏未读角标听 messagesChanged()（见那两个 store 的
    // notifyRemoteChangesApplied()）。同一个 payload 可能来自 pull，也可能
    // 来自 push 响应里的 conflicts 部分（两处都调这个方法），两边都需要刷新。
    if (teamsApplied)
        m_teamStore->notifyRemoteChangesApplied();
    if (messagesApplied && m_messageStore)
        m_messageStore->notifyRemoteChangesApplied();
}

void SyncClient::performTeamsPush()
{
    const qint64 since = m_teamsWatermarkMs;
    const QVector<Team> teams = m_teamStore->teamsChangedSince(since);
    const QVector<TeamMember> memberships = m_teamStore->membershipsChangedSince(since);
    const QVector<TeamStore::TeamTombstone> teamTombstones = m_teamStore->pendingTeamTombstones();
    const QVector<TeamStore::MembershipTombstone> membershipTombstones = m_teamStore->pendingMembershipTombstones();
    const QVector<Message> messages =
        m_messageStore ? m_messageStore->messagesChangedSince(since) : QVector<Message>();
    const QVector<MessageStore::MessageTombstone> messageTombstones =
        m_messageStore ? m_messageStore->pendingTombstones() : QVector<MessageStore::MessageTombstone>();

    const QString myEmail = TeamStore::currentUserEmail();

    // 跟下面 memberships 那段同一个道理(见那边的详细注释)：teamsChangedSince()
    // 会把"刚从这一轮 pull 落地、其实我根本没改过"的团队也收进来——服务端
    // 只允许创建者编辑团队(见 server/teams/api.py _push_teams 的
    // created_by_id 检查，比 memberships 更严格，不接受"随便一个管理员")。
    // 这一轮的功能范围内，"myRole==Admin"就等价于"是不是创建者"(邀请成员
    // 目前永远给 role=member，没有"设成管理员"这个操作，见
    // TeamStore::inviteMembers())——已经同步过、但我不是管理员的团队，原样
    // 回推只会被拒绝，不用白跑一趟。
    QJsonArray teamsJson;
    for (const Team &t : teams) {
        if (t.synced && t.myRole != TeamRole::Admin)
            continue;
        QJsonObject o;
        o[QStringLiteral("id")] = t.id;
        o[QStringLiteral("name")] = t.name;
        o[QStringLiteral("org")] = t.org;
        o[QStringLiteral("description")] = t.description;
        o[QStringLiteral("requires_approval")] = t.requiresApproval;
        o[QStringLiteral("updated_at")] = epochMsToIso(t.updatedAt);
        teamsJson.append(o);
    }
    QStringList teamTombstoneIds;
    for (const TeamStore::TeamTombstone &tb : teamTombstones) {
        QJsonObject o;
        o[QStringLiteral("id")] = tb.id;
        o[QStringLiteral("deleted_at")] = epochMsToIso(tb.deletedAt);
        o[QStringLiteral("updated_at")] = epochMsToIso(tb.deletedAt);
        teamsJson.append(o);
        teamTombstoneIds << tb.id;
    }

    // memberships 的字段裁剪——服务端对"自己编辑自己的行"限制得很严(只能碰
    // status/deleted_at，见 server/teams/api.py
    // _self_edit_touches_protected_field())，多带一个 role/joined_at 哪怕
    // 值没变化也会被拒绝；从没同步过的新行/别人的行则没有这个限制，见
    // teammodels.h TeamMember::synced 的注释。
    //
    // 另外一个必须过滤掉的情况(实测踩到过)：membershipsChangedSince(since)
    // 是按"这一行 updatedAt 是否晚于*上一次*水位线"筛选的，而水位线要等
    // 这整个 push 周期结束才会往前推进——所以刚从这一轮 pull 落地的、
    // 属于*别人*的行(比如团队里其他成员的行)，updatedAt 也会晚于旧水位线，
    // 跟着被收进这次要 push 的集合里，尽管本地压根没有改过它，纯粹是"刚
    // 拉下来"。这种情况下原样带着 role 回推给服务端，如果我不是这个团队的
    // 管理员，会被 _push_memberships 当成"改别人的行"直接拒绝(进
    // rejected 桶，见下面处理 rejected 的注释)——数据不会错，但纯属多余的
    // 一次往返 + 一条 rejected 日志。既然"不是自己、也不是这个团队的管理员"
    // 的行本来就没有任何字段是我有权改的，干脆不推，见下面的 continue。
    QJsonArray membershipsJson;
    for (const TeamMember &m : memberships) {
        const bool isSelf = !myEmail.isEmpty() && m.email.compare(myEmail, Qt::CaseInsensitive) == 0;
        if (m.synced && !isSelf) {
            const std::optional<Team> owningTeam = m_teamStore->findTeam(m.teamId);
            const bool amAdminOfThisTeam = owningTeam && owningTeam->myRole == TeamRole::Admin;
            if (!amAdminOfThisTeam)
                continue; // 别人的、已存在的行，我又不是这个团队的管理员——没有任何字段我有权改，不用推
        }
        QJsonObject o;
        o[QStringLiteral("id")] = m.id;
        o[QStringLiteral("team")] = m.teamId;
        o[QStringLiteral("status")] = memberStatusCode(m.status);
        o[QStringLiteral("updated_at")] = epochMsToIso(m.updatedAt);
        if (!m.synced) {
            o[QStringLiteral("role")] = teamRoleCode(m.role);
            if (m.userId != 0)
                o[QStringLiteral("user")] = m.userId;
            else if (!m.inviteEmail.isEmpty())
                o[QStringLiteral("invite_email")] = m.inviteEmail;
            if (m.status == MemberStatus::Active && m.joinedAt > 0)
                o[QStringLiteral("joined_at")] = epochMsToIso(m.joinedAt);
        } else if (!isSelf) {
            o[QStringLiteral("role")] = teamRoleCode(m.role);
        }
        // else：已存在 + 自己的行——只带 id/team/status/updated_at(+
        // deleted_at，如果是墓碑)，一个字段都不多带。
        membershipsJson.append(o);
    }
    QStringList membershipTombstoneIds;
    for (const TeamStore::MembershipTombstone &tb : membershipTombstones) {
        QJsonObject o;
        o[QStringLiteral("id")] = tb.id;
        o[QStringLiteral("team")] = tb.teamId;
        o[QStringLiteral("deleted_at")] = epochMsToIso(tb.deletedAt);
        o[QStringLiteral("updated_at")] = epochMsToIso(tb.deletedAt);
        membershipsJson.append(o);
        membershipTombstoneIds << tb.id;
    }

    QJsonArray messagesJson;
    for (const Message &m : messages) {
        QJsonObject o;
        o[QStringLiteral("id")] = m.id;
        o[QStringLiteral("category")] = messageCategoryCode(m.category);
        o[QStringLiteral("title")] = m.title;
        o[QStringLiteral("body")] = m.body;
        if (!m.teamId.isEmpty())
            o[QStringLiteral("team")] = m.teamId;
        o[QStringLiteral("read")] = m.read;
        o[QStringLiteral("resolved")] = m.resolved;
        o[QStringLiteral("resolution_text")] = m.resolutionText;
        o[QStringLiteral("updated_at")] = epochMsToIso(m.updatedAt);
        messagesJson.append(o);
    }
    QStringList messageTombstoneIds;
    for (const MessageStore::MessageTombstone &tb : messageTombstones) {
        QJsonObject o;
        o[QStringLiteral("id")] = tb.id;
        o[QStringLiteral("deleted_at")] = epochMsToIso(tb.deletedAt);
        o[QStringLiteral("updated_at")] = epochMsToIso(tb.deletedAt);
        messagesJson.append(o);
        messageTombstoneIds << tb.id;
    }

    QJsonObject body;
    body[QStringLiteral("teams")] = teamsJson;
    body[QStringLiteral("memberships")] = membershipsJson;
    body[QStringLiteral("messages")] = messagesJson;

    QNetworkReply *reply = m_network->post(jsonRequest(QStringLiteral("/api/teams/push/"), m_accessToken),
                                            QJsonDocument(body).toJson(QJsonDocument::Compact));
    connect(reply, &QNetworkReply::finished, this,
            [this, reply, teamTombstoneIds, membershipTombstoneIds, messageTombstoneIds]() {
                reply->deleteLater();
                if (reply->error() != QNetworkReply::NoError) {
                    const QString message = failedReplyMessage(reply);
                    qWarning() << "[sync] 团队与消息 push 失败:" << message;
                    finishSync(false, message);
                    return;
                }

                const QJsonObject root = QJsonDocument::fromJson(reply->readAll()).object();
                const QJsonObject applied = root.value(QStringLiteral("applied")).toObject();

                for (const QJsonValue &v : applied.value(QStringLiteral("teams")).toArray()) {
                    const QJsonObject o = v.toObject();
                    m_teamStore->markTeamSynced(o.value(QStringLiteral("id")).toString(),
                                                 isoToEpochMs(o.value(QStringLiteral("updated_at")).toString()));
                }
                for (const QJsonValue &v : applied.value(QStringLiteral("memberships")).toArray()) {
                    const QJsonObject o = v.toObject();
                    m_teamStore->markMembershipSynced(
                        o.value(QStringLiteral("team")).toString(), o.value(QStringLiteral("id")).toString(),
                        isoToEpochMs(o.value(QStringLiteral("updated_at")).toString()));
                }
                if (m_messageStore) {
                    for (const QJsonValue &v : applied.value(QStringLiteral("messages")).toArray()) {
                        const QJsonObject o = v.toObject();
                        m_messageStore->markMessageSynced(
                            o.value(QStringLiteral("id")).toString(),
                            isoToEpochMs(o.value(QStringLiteral("updated_at")).toString()));
                    }
                }

                const QJsonObject teamConflicts = root.value(QStringLiteral("conflicts")).toObject();
                // 冲突快照——只做"团队"这一级(名称/组织/描述/加入方式)，不做
                // "团队成员"这一级：TeamStore 没有一个通用的"改某个成员任意
                // 字段"方法(成员变更都是走 removeMember()/approveJoinRequest()
                // 这类语义明确的动作方法)，member 冲突这轮继续走原来的
                // "服务端版本静默覆盖"，不进冲突对话框。
                for (const QJsonValue &v : teamConflicts.value(QStringLiteral("teams")).toArray()) {
                    const QJsonObject o = v.toObject();
                    const QString teamId = o.value(QStringLiteral("id")).toString();
                    const std::optional<Team> local = m_teamStore->findTeam(teamId);
                    if (!local)
                        continue;
                    const Team snapshot = *local;
                    m_pendingConflicts.append(ConflictItem{
                        tr("团队"), snapshot.name,
                        tr("%1 人").arg(snapshot.members.size()),
                        o.value(QStringLiteral("name")).toString(),
                        [this, snapshot]() {
                            // updateTeamProfile() 只有当前用户是这个团队的
                            // 管理员才会真的写(见 teamstore.h 的注释)，非
                            // 管理员选"改回本机"这里会静默不生效——这是
                            // 已有方法自带的权限限制，不是这里漏做校验。
                            m_teamStore->updateTeamProfile(snapshot.id, snapshot.name, snapshot.org,
                                                            snapshot.description, snapshot.requiresApproval);
                        }});
                }
                applyTeamsPayload(teamConflicts);

                // rejected——服务端因为权限/业务规则拒绝的条目，不是 LWW
                // 冲突。按计划文档的指引："客户端这一条直接丢弃改动，下次
                // pull 会拿到服务端权威状态覆盖回来"——这里只打日志，不做
                // 特殊处理：不把它们标记成 synced，下次 pull 时只要服务端
                // 有(或没有)对应行，applyRemoteTeam()/applyRemoteMembership()
                // 的 LWW 比较自然会用服务端版本覆盖掉本地这条没推送成功的
                // 改动，不需要额外的协调代码。
                const QJsonObject rejected = root.value(QStringLiteral("rejected")).toObject();
                for (const QString &kind :
                     {QStringLiteral("teams"), QStringLiteral("memberships"), QStringLiteral("messages")}) {
                    for (const QJsonValue &v : rejected.value(kind).toArray()) {
                        const QJsonObject o = v.toObject();
                        qWarning() << "teams push rejected:" << kind << o.value(QStringLiteral("id")).toString()
                                   << o.value(QStringLiteral("reason")).toString();
                    }
                }

                m_teamStore->clearTeamTombstones(teamTombstoneIds);
                m_teamStore->clearMembershipTombstones(membershipTombstoneIds);
                if (m_messageStore)
                    m_messageStore->clearTombstones(messageTombstoneIds);

                m_teamsWatermarkMs = m_pendingTeamsWatermarkMs;
                finishSync(true, QString());
            });
}
