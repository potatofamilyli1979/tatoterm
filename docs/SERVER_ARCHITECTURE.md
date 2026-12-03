# TatoTerm 后端架构（Phase 6：账号同步 + 论坛）

对应 `docs/ARCHITECTURE.md` 里的 Phase 6a——账号系统、连接配置同步、三板块论坛的
Django 后端。

**代码在独立的私有仓库 <https://github.com/potatofamilyli1979/tatoterm-server>**，
不再跟 Qt 客户端放在同一个仓库（技术栈和部署生命周期本来就完全独立）。这份文档
保留在客户端仓库里，是因为客户端的 `SyncClient`/`ProfileStore` 要按同一份协议
对齐字段和 LWW/墓碑语义。

## 1. 技术选型

| 领域 | 选择 |
|---|---|
| 框架 | Django 6 + Django REST Framework |
| 数据库 | 生产用 PostgreSQL 16；本地开发用 SQLite（`config/settings/dev.py`，免装 Postgres） |
| 认证 | 网页端(账号管理页/论坛)：Django session + CSRF。TatoTerm 桌面客户端：`djangorestframework-simplejwt`(JWT access/refresh) |
| 部署 | Docker Compose：`web`(gunicorn) + `db`(postgres) + `nginx`(反代+静态/媒体文件)，跑在自己的云主机上 |
| 头像/媒体存储 | 本地磁盘(`MEDIA_ROOT`)，Nginx 直接 serve `/media/`；单机部署够用，以后要做冗余再换 `django-storages` |

## 2. 目录结构

```
server/
  manage.py
  requirements.txt / requirements-dev.txt
  Dockerfile
  docker-compose.yml
  nginx/tatoterm.conf
  .env.example
  config/                # Django project
    settings/{base,dev,prod}.py
    urls.py / wsgi.py / asgi.py
  accounts/              # 账号系统
  sync/                  # 连接配置同步
  forum/                 # 三板块论坛
  teams/                 # 团队/成员/消息
  knowledgebase/         # 知识库
  releases/              # 版本发布
  assist/                # 团队远程协助（见 docs/REMOTE_ASSIST.md）
  templates/             # 全局 base.html + 各 app 的模板
  static/
```

> **服务端已经是 ASGI**（团队远程协助那一步改的）：`config/asgi.py` 用
> `ProtocolTypeRouter` 把 HTTP 交给 Django、`/ws/**` 交给 Channels；生产用 daphne
> （Dockerfile 的 CMD 与 compose 的 command），channel layer 走 redis
> （`REDIS_URL`，compose 里有 `redis:7-alpine`）。**dev 设置下用的是
> `InMemoryChannelLayer`**，够本地跑（同一进程内的 REST→WS 推送是通的），但跨进程/
> 多 worker 必须 redis。nginx 那条 `/ws/` 的 Upgrade 配置见 `nginx/tatoterm.conf`。
> 设计见 [`docs/REMOTE_ASSIST.md`](REMOTE_ASSIST.md)。

这些 app 之间只通过 `User` / `Team` 外键关联，没有循环依赖——
以后要单独重构某一块（比如论坛想换成更专业的方案）不会牵连别的。

## 3. 账号系统(`accounts`)

**模型**：`User`(`AbstractBaseUser` + `PermissionsMixin`，没有 `username`——登录身份
是邮箱，`AUTH_USER_MODEL = "accounts.User"`)

| 字段 | 说明 |
|---|---|
| `email` | 登录身份(`USERNAME_FIELD = "email"`)，唯一 |
| `phone_number` | 注册时收集，暂不校验格式/不接短信验证，为以后铺垫 |
| `password` | Django 自带的哈希存储 |
| `nickname` | 展示用昵称 |
| `avatar` | `ImageField`，上传路径 `avatars/<user_id>.<ext>`，重新上传直接覆盖旧文件 |
| `is_active` | **邮箱验证通过之前是 `False`**，两条登录路径(session/JWT)底层都会检查这个字段，未验证账号自然登录不了 |
| `created_at` | 注册时间 |

**注册 + 邮箱验证流程**(纯网页，桌面客户端不做注册，只登录)：
`/accounts/register/` 提交邮箱+手机号+密码 → 建一条 `is_active=False` 的 `User` +
一条 `EmailVerificationToken`(UUID，24 小时有效)→ 发验证邮件(`accounts/emails.py`
的 `send_verification_email()`)→ 用户点邮件里的链接 `/accounts/verify-email/<token>/`
→ `is_active` 翻 `True`，之后网页/客户端都能登录。`/accounts/resend-verification/`
可以重新发一封，无论邮箱是否存在都给同样的提示，防止拿来探测已注册邮箱。

**认证两条腿走路**：
- 网页(账号管理页、论坛)：`django.contrib.auth` 自带的登录/登出/改密视图，session+CSRF。
- 桌面客户端：`POST /api/auth/token/`(邮箱+密码换 access/refresh JWT——
  `djangorestframework-simplejwt` 按 `User.USERNAME_FIELD` 自动把请求体字段名定成
  `email`，不是 `username`)、`POST /api/auth/token/refresh/`，后续同步请求带
  `Authorization: Bearer <access>`。

**端点**：

| 方法 | 路径 | 说明 |
|---|---|---|
| POST | `/api/auth/token/` | 邮箱+密码登录换 JWT(simplejwt 自带视图，body: `{"email", "password"}`) |
| POST | `/api/auth/token/refresh/` | 用 refresh token 换新 access token |
| GET/PATCH | `/api/me/` | 查看/更新自己的资料(昵称/头像/手机号)，JWT 鉴权 |
| — | `/accounts/register/`、`/accounts/register/pending/`、`/accounts/verify-email/<uuid:token>/`、`/accounts/resend-verification/` | 注册 + 邮箱验证(网页) |
| — | `/accounts/login/`、`/accounts/logout/`、`/accounts/profile/`、`/accounts/password/` | 网页版账号管理(session 登录) |

**邮件发送配置**：`EMAIL_HOST`/`EMAIL_PORT`/`EMAIL_HOST_USER`/`EMAIL_HOST_PASSWORD`/
`EMAIL_USE_TLS`/`DEFAULT_FROM_EMAIL` 走环境变量(`.env.example` 有占位)，生产默认走
标准 SMTP；本地开发(`config/settings/dev.py`)强制用 Django 自带的 console backend，
验证邮件直接打印到控制台，不需要真实邮箱账号就能测完整流程。

## 4. 连接配置同步(`sync`)

**核心原则**：服务端存的是客户端 `ConnectionProfile`(`src/core/connectionprofile.h`)
去掉凭据字段之后的镜像——`credentialRef` 指向的系统密钥链条目、密码、私钥口令
**完全不出现在服务端数据库里**。换新设备后这些要重新手输一次，这是有意为之的
安全边界，不是遗漏。

**模型**（主键统一用 UUID，不用客户端本地的自增 id，避免多设备各自生成的 id 冲突）：

| 模型 | 字段 | 说明 |
|---|---|---|
| `SyncGroup` | `id`(UUID) `owner` `parent`(自引用，可空) `name` `updated_at` `deleted_at` | 对应客户端 `ConnectionGroup` |
| `SyncTag` | `id`(UUID) `owner` `name` `updated_at` `deleted_at` | |
| `SyncProfile` | `id`(UUID) `owner` `name` `protocol` `host` `port` `username` `auth_method` `private_key_path` `jump_host`(自引用) `group`(FK) `tags`(M2M) `favorite` `login_command` `terminal_color_scheme` `protocol_options`(JSON) `updated_at` `deleted_at` | 没有 `credential_ref`/密码列 |

`updated_at`(`auto_now`) 是增量拉取和冲突判定的依据；`deleted_at` 非空 = 墓碑，
表示"这条在某个设备上被删了，其它设备同步时也要删掉本地那份"。

**端点**：

| 方法 | 路径 | 说明 |
|---|---|---|
| GET | `/api/sync/pull/?since=<ISO时间戳>` | 拉取该用户自 `since` 起变化的 `groups`/`tags`/`profiles`(含墓碑)；不传 `since` = 全量 |
| POST | `/api/sync/push/` | 推送本地变更，body: `{"groups": [...], "tags": [...], "profiles": [...]}`，逐条按 `id` upsert；响应 `{"applied": …, "conflicts": …, "rejected": …}` |

**冲突策略**：last-write-wins，按 `updated_at` 比较。push 时如果服务端某条记录的
`updated_at` 不早于客户端传上来的版本，服务端丢弃客户端这条改动，把服务端当前
版本放进响应的 `conflicts` 里，客户端据此覆盖本地缓存，不出二次弹窗要求用户
手动合并。

**`rejected`（id 属于别的账号，2026-09-14 已修）**：查 id 时**不能带 `owner`
过滤**。客户端换过账号之后，本地记录还带着上一个账号分配的那个 UUID；带上
`owner` 查不到它，就会当新记录 INSERT，而那个 UUID 在库里真的存在（属于另一个
账号）→ 撞主键 → `psycopg2.errors.UniqueViolation` → 整个请求 500，客户端只看到
一个 HTTP 500、账号面板的待同步计数永远清不掉，而且**同一轮里排在连接后面的
知识库/团队那几段全都不会执行**（一条坏记录卡住整条链，`syncclient.cpp` 的同步链
是任一阶段失败就整轮结束）。

现在按 id（不带 owner）查，查到是别人的就丢进 `rejected` 明确拒收这一条、不影响
同一批里其它记录；客户端拿到 `rejected` 后清掉本地那条的 `server_id` 并把
`updated_at` 顶到水位线之后，下一轮以全新的 UUID 重新推上来。跟 `teams/api.py`
一直以来的做法一致（`sync` 与 `knowledgebase` 两处是漏了）。**注意不能改成"服务端
偷偷换个 id 写进去"**：客户端是按"我发上去的那个 id"回写本地 `server_id` 的，换了
就对不上，下一轮又会当新记录再写一遍，每轮同步在服务端多一份副本。

对应测试：`server/sync/tests.py`、`server/knowledgebase/tests.py`。

**跨账号引用的收紧（2026-09-10 已修）**：`jump_host`/`group`/`tags` 的序列化
queryset 原来没有按 `owner` 过滤——不是"理论上存在"，实测验证过确实可利用：push
一条 `group` 指向别人分组的连接，返回 200 且真的挂上去了。现在两道：

1. `sync/serializers.py` 的 `OwnerScopedRelatedMixin` 把这几个关系字段的候选集
   限制成调用者自己名下的记录（要求 view 把 `request` 传进 serializer context，
   不传的话这一层直接不生效）。
2. `sync/api.py` 的 `_drop_foreign_references()` 在校验之前先把不属于自己的引用
   抹掉。光有第 1 条的话，一条陈旧引用会让整个请求 400、**一条都不写入**，整条
   连接同步永久停摆——知识库那边刚因为同样的原因坏过（`shared_team` 指向不存在
   的团队）。抹掉之后记录本身照常同步，只丢掉那个本来就不成立的引用。

知识库那边的同类问题见 `knowledgebase/api.py` 的 `_sanitize_share_target()`：
`shared_team` 原来也只校验外键存在、不校验团队是不是调用者自己的。

**客户端侧(Phase 6b，已完成)**：
- `ProfileStore` 的 SQLite 表加了 `server_id` 列 + 独立的 `sync_tombstones` 墓碑表
  (本地是真删行，不是软删，删除事件靠墓碑表传播，见 `profilestore.cpp` 顶部注释)。
- `core/syncclient.h/cpp` 走上面这两个端点做定期(5 分钟)/手动同步；pull 落地时也做了
  last-write-wins 比较(不只 push 侧)，避免"本地刚编辑完还没来得及推上去，就被 pull
  回来的旧版本覆盖掉"。
- `IconRail`(见 `connectionmanager/connectionmanagerview.cpp`)新增一个入口图标，
  点开 `AccountSyncDialog` 登录/查看同步状态/手动同步。
- 服务器地址：`core/serverurl.h` 的 `kDefaultServerBaseUrl` 是默认值（线上
  `http://49.232.32.237:8086`，还没有域名和 TLS），QSettings 的 `sync/serverUrl`
  覆盖它，设置页"账号与同步 · 服务器地址"那一行可改(改完会先退登录——旧服务器
  签的 token 和本地缓存的 `server_id` 对新服务器都无效)。本地跑 dev 服务器时就是
  靠这一行指到 `http://127.0.0.1:8811`。
  **这是过渡手段**：计划是注册正式域名之后把域名写回那个常量，这一行到时候
  可以去掉。别在这基础上叠"多服务器切换""地址历史"之类的东西。

## 4.1 设备(`accounts.Device`，Phase 6e)

客户端每次同步开头 `POST /api/devices/heartbeat/` 上报一次自己，服务端据此维护
网页账号管理页(`/accounts/profile/`)上的"已同步设备"列表。

- **`device_id` 由客户端生成**并持久化在本机(QSettings `sync/deviceId`，一个
  UUID)，不是服务端分配的：客户端要在*登录之前*就有稳定标识(每个 API 请求都带
  `X-TatoTerm-Device` 头)，而且换账号登录时应该还是同一台设备，服务端分配这两点
  都做不到。它只是标识，不承担鉴权职责——鉴权始终是 JWT。
- `(user, device_id)` 联合唯一，不是 `device_id` 全局唯一：同一台机器换账号登录是
  正常操作，两个账号各自看到"这台设备"，互不影响。
- **撤销**打 `revoked_at` 标记、不删行。删行的话被撤销的客户端下次同步会当成新
  设备重新注册，撤销等于没做；所以已撤销的条目会一直留在表里(网页上压暗显示)。
- 撤销之后所有同步端点(`sync`/`knowledgebase`/`teams`)对这台设备回 403 +
  `{"detail":"device_revoked"}`，由 `accounts/permissions.py` 的 `DeviceNotRevoked`
  统一拦；客户端认这个 detail 清掉本地登录态并提示重新登录
  (`SyncClient::handleDeviceRevokedIfNeeded()`)。**没带设备头的请求一律放行**——
  老版本客户端不带这个头，不能因为升级服务端就把它们全挡在门外。
- 心跳端点本身**不挂** `DeviceNotRevoked`：被撤销的设备也要能调到它，好从
  `{"revoked": true}` 里知道自己被撤销了；挂上的话它只会收到 403 还得猜原因。
- 撤销不是即时的安全吊销：JWT 无状态，已签发的 access token 服务端收不回来，
  只是它的下一次同步请求会被拒。access token 有效期很短，影响窗口就是这一小段。
- 心跳里的 `name`/`platform`/`app_version` **给了才覆盖**，空值不写入——心跳的语义
  是"我还在，顺便报一下我是谁"，一个没带这些字段的请求不该把列表里已有的信息
  抹成空白。

## 4.2 文档讨论与私信

知识库文档的讨论区（`server/knowledgebase/comments.py`）和一对一私信
（`server/directmessages/`）。两者都是**服务端唯一真源、客户端按需现拉**，不走
`sync` app 那套 UUID + LWW + 墓碑的增量同步：讨论/私信是"看当下"的数据，缓存到
本地再合并要额外处理别人删评论、已读状态这些分支，收益远小于成本。

**文档讨论**：`KbComment(document/author/parent/body/created_at/deleted_at)`，
`parent` 只做一层引用（回复某一条评论），客户端按 parent 组织成"顶层评论 +
回复"。可见性复用 `knowledgebase/shared.py` 的 `visible_shared_documents()`：自己的
文档 + 别人共享给我且此刻可见的文档，谁能看正文谁就能看/发讨论；看不见的文档
统一 404，不区分"不存在"和"没权限"。

| 路径 | 说明 |
|---|---|
| `GET /api/kb/documents/<uuid>/comments/` | 评论列表（含回复，按 created_at 升序） |
| `POST /api/kb/documents/<uuid>/comments/` | 发评论/回复，body `{"body": "...", "parent": "<uuid|null>"}` |
| `/kb/<uuid>/comment/`（网页） | 网页端发评论，`next` 不需要传，按 owner 跳回编辑页或共享详情页 |

**私信**：`DirectMessage(sender/recipient/body/created_at/read_at/deleted_at)`。
不做 Conversation 表——一段会话就是"两个用户之间的全部消息"，会话列表按对端
聚合现算。`read_at` 为空即收件人未读；发送方自己不参与未读计数。

| 路径 | 说明 |
|---|---|
| `GET /api/messages/threads/` | 会话列表：对端、最后一条消息、未读数，按最后消息倒序 |
| `GET /api/messages/unread/` | 未读总数（图标栏角标） |
| `GET /api/messages/with/<user_id>/?after=<ISO>` | 某段会话的消息（`after` 用于轮询增量，不传给最近 200 条） |
| `POST /api/messages/with/<user_id>/` | 发私信，body `{"body": "..."}` |
| `POST /api/messages/with/<user_id>/read/` | 把对端发给我的未读全部标已读 |

客户端入口：知识库编辑器/共享文档下方的「讨论」按钮（上下分栏、10 秒轮询），
以及左侧图标栏的「私信」（会话列表 + 对话，10 秒轮询）。讨论区每条评论上的
「私信」直接打开与该评论作者的会话；「新建私信」从团队成员里选人
（`TeamMember.userId` 必须是服务端已解析的真实用户 id）。

## 5. 论坛(`forum`)

三个板块**固定**、不可由用户新建，靠一条数据迁移(`forum/migrations/0002_seed_categories.py`)
写死：

| slug | 名称 |
|---|---|
| `discussion` | 使用交流 |
| `bug-report` | 问题报告 |
| `feature-request` | 新功能建议 |

**模型**：`Category`(slug/name/description/order) → `Thread`(category/author/title/
`is_pinned`/`is_locked`) → `Post`(thread/author/`body`(Markdown 源文本)/`created_at`/
`edited_at`)。约定"一个 Thread 至少有一个 Post"：发帖 = 同时建 Thread + 第一条 Post，
回帖 = 在已有 Thread 下加 Post，Thread 本身不单独存正文。

**页面**(纯网页，不在 TatoTerm 客户端里嵌入)：

| 路径 | 说明 |
|---|---|
| `/` | 板块列表 |
| `/c/<slug>/` | 某板块下的帖子列表 |
| `/c/<slug>/new/` | 发新帖(需登录) |
| `/t/<id>/` | 帖子详情(楼层式 Post 列表 + 回复表单) |
| `/t/<id>/reply/` | 回帖(需登录，`POST`) |

v1 先把"发帖-讨论"这个核心闭环做对，不做点赞/表情/@提醒/搜索这些增强——
按需求出现再加。

## 5.1 版本发布(`releases`)

客户端升级的后台。**管理界面就是 Django admin**（`/admin/releases/`）：建一个
"发布"（版本号、渠道、更新说明、最低支持版本），在同一页里上传各平台/格式的
安装包和签名，勾"已发布"之后客户端才看得到。

**签名**：安装包必须带 Ed25519 签名，上传时服务器当场验签，不过就拒收。私钥
**只在发布者本地**（`packaging/release/sign-release.py genkey` 生成在
`~/.config/tatoterm-release/signing.key`），服务器只有公钥
`RELEASE_SIGNING_PUBLIC_KEY`，客户端内置同一把公钥、下载后再验一次。被签的
不是整个文件，是 `版本号+平台+格式+sha256` 这段清单（格式见
`releases/signing.py`，跟签名工具、客户端三处必须逐字节一致）——把版本号签
进去，旧的合法包就没法冒充新版本。这是在只有 HTTP、没有 TLS 的情况下还敢让
客户端替换自己的前提。

**接口**（公开，不要求登录——大多数终端用户不注册账号，也得能收到升级）：
- `GET /api/releases/check/?channel=stable|beta&platform=linux-x86_64|windows-x86_64&package=appimage|deb|exe&current=0.1.0`
  —— 平台和格式必须配对：Linux 只有 appimage/deb，Windows 只有 exe（Inno Setup 安装器；便携版 zip
  不走在线升级），配错直接 400，上传时也按同一张表拒收（`releases/models.py` 的 `PLATFORM_FORMATS`）。
  —— 参数叫 `package` 不叫 `format`：`format` 是 DRF 的保留参数，会被当成
  "用某个渲染器输出"，直接 404。
- `GET /api/releases/assets/<id>/download/` —— 记一次下载，302 到 `/media/`
  下的文件，由 nginx 直接发。

**规则**：测试版渠道也收稳定版（谁新给谁）；只看有对应平台/格式安装包的发布；
强制升级取所有比客户端新的版本里**最高的**那条"最低支持版本"（否则发一个没设
强制的小版本就把强制绕过去了）；版本号按数字比较（`0.10.0 > 0.9.0`）。统计只
存"每天每个版本检查了几次"和每个包的下载次数，不存 IP 和设备。

**部署注意**：nginx 只给 `/admin/` 放开到 1024M 请求体（全局仍是 10M），
gunicorn 超时提到 120 秒（上传后要算哈希、验签）。`.env` 里要配
`RELEASE_SIGNING_PUBLIC_KEY`，没配的话后台拒收一切安装包，`deploy.sh` 会提醒。

**Windows 安装器**：客户端（只有用安装器装的才自动升级，判断依据是 exe 旁有 Inno Setup 的
`unins000.exe`）下载 exe、验签后先退出自己，再以 `/SILENT /RELAUNCH=1` 静默运行安装器覆盖安装，
装完由安装器重新打开 TatoTerm。exe 在跑 `sign-release.py` 之前要先做完 Authenticode 代码签名——
代码签名会改写文件，顺序反了 sha256 就对不上。

测试：`python manage.py test releases`（签名、检查规则、平台/格式配对、下载计数、admin 一次
提交新建发布并上传安装包）。

## 6. 部署

`server/docker-compose.yml` 三个服务：`db`(postgres:16) / `web`(Dockerfile 里装依赖，
gunicorn 跑 `config.wsgi:application`，启动时自动 `migrate`+`collectstatic`) / `nginx`
(反代 `web` + 直接 serve `/static/`、`/media/`)。

`.env.example` 列出需要的环境变量(`SECRET_KEY`/`POSTGRES_*`/`ALLOWED_HOSTS`/JWT 有效期)，
复制成 `.env` 后按实际云主机环境填值，真正的 `.env` 不进 git。

生产上线前还要做但这一轮没做的：真实域名 + TLS 证书(certbot 或
nginx-proxy+acme-companion)、`nginx/tatoterm.conf` 里的 `server_name` 换成实际域名。

### 本地开发

```bash
cd server
python -m venv .venv && source .venv/bin/activate
pip install -r requirements-dev.txt
python manage.py migrate          # 默认走 dev settings，SQLite，不用装 Postgres
python manage.py createsuperuser
python manage.py runserver
```

打开 `http://127.0.0.1:8000/admin/` 能看到 `accounts`/`sync`/`forum` 三个 app 的模型；
`http://127.0.0.1:8000/` 是论坛首页，能看到写死的三个板块。

### 用 Docker Compose 跑生产配置

把这个仓库(或者至少 `server/` 这一个目录)拷到目标云主机上，跑一键部署脚本：

```bash
cd server
./deploy.sh
```

第一次跑会交互式问几个问题(对外域名/IP、nginx 端口、SMTP 账号——每一项都有
默认值，直接回车就用默认值)，生成 `.env`(`SECRET_KEY`/`POSTGRES_PASSWORD`
是脚本自动随机生成的，不用自己填)，然后 `docker compose up -d --build` 拉
三个容器起来(`db`/`web`/`nginx`)。`.env` 已经存在时直接跳过生成这一步，
重新跑这个脚本等价于拉最新代码后升级重启。

不想交互、想手动控制每个变量的话，照 `.env.example` 的说明手动
`cp .env.example .env` 改完再自己 `docker compose up -d --build` 也一样，
`deploy.sh` 只是把这几步包了一层交互式向导，不是必须路径。

nginx 对外端口由 `.env` 的 `NGINX_PORT` 决定(默认 `8086`)，只影响宿主机
端口映射，不用改 `nginx/tatoterm.conf`。
