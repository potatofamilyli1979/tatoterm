"""第十三批：团队远程协助（邀请/接受、协助标记、审计、消息中心入口）。

EN 逐条手写；TW 只写要在 opencc s2twp 底稿之上覆盖的台湾用语。这一批里跟本仓
既有译法必须一致的几条（不能只靠 opencc）：
    连接 → 連線（opencc 会给「連接」）、服务器/服务端 → 伺服器/伺服端、
    消息 → 訊息、只读 → 唯讀、会话 → 工作階段、终端 → 終端機、
    屏幕 → 螢幕、数据 → 資料、录制 → 錄製、保存 → 儲存、
    登出/登录 → 登入、账号 → 帳號、远程 → 遠端（opencc 会给「遠程」）。
"""

EN = {
    # ---------- AssistClient：连接层 ----------
    "收到格式不对的协助数据帧": "Received a malformed assist data frame",
    "连接已断开": "Disconnected",
    "长时间没有收到协助服务的消息": "No message from the assist service for a long time",
    "协助功能没有配置凭据获取方式": "The assist feature has no credential provider configured",
    "服务器地址无效，无法连接协助服务": "The server address is invalid; cannot connect to the assist service",
    "连不上协助服务，正在重试…": "Cannot reach the assist service, retrying…",
    "协助连接已断开": "The assist connection was closed",
    "协助数据积压过多（对端长时间没响应），已中断本次协助":
        "Too much assist data backed up (the peer has not responded for a long time); "
        "this assist session was aborted",

    # ---------- AssistHost / AssistViewerSession ----------
    "协助会话已结束": "The assist session has ended",
    "服务端没有返回协助凭据": "The server did not return an assist credential",
    "协助已结束": "The assist session ended",
    "远程协助": "Remote assist",
    "协助 · %1": "Assist · %1",
    "等待主人连上来": "Waiting for the owner to connect",
    "当前只读 · 请让主人开放操作权限": "View only right now · ask the owner to allow operating",
    "控制权在主人手里 · 请让主人移交控制权": "The owner has control · ask them to hand it over",
    "输入被服务端驳回 · 控制权不在你手里": "Input rejected by the server · you do not have control",
    "可操作 · 控制权在你": "Can operate · you have control",
    "只读": "View only",
    "可操作 · 控制权在主人": "Can operate · the owner has control",
    " · %1": " · %1",
    " · 正在录制": " · Recording",
    "协助已结束：%1": "The assist session ended: %1",

    # ---------- AssistIncomingDialog：收到邀请 ----------
    "有人请你协助": "Someone is asking for your help",
    "%1（%2）": "%1 (%2)",
    "%1 请求你远程协助": "%1 is asking you to assist remotely",
    "想共享": "Wants to share",
    "你能做什么": "What you can do",
    "看对方的屏幕，并且**可以操作**（键盘输入会真的进对方机器）。同一时刻只有一方能操作，控制权默认在对方手里。":
        "You can see the other side's screen **and operate it** (your keystrokes really do reach their "
        "machine). Only one side can operate at a time; control starts with them.",
    "只能看对方的屏幕，无法输入。": "You can only watch the other side's screen; you cannot type.",
    "对方随时可以结束共享，也可以收回操作权限。":
        "The other side can stop sharing or take back control at any time.",
    "拒绝": "Decline",
    "接受并加入": "Accept and join",

    # ---------- AssistInviteDialog：发起邀请 ----------
    "邀请远程协助": "Invite someone to assist",
    "团队": "Team",
    "请谁协助": "Who should help",
    "对方可以做什么": "What they can do",
    "只能看": "View only",
    "可以操作": "Can operate",
    "共享内容": "Shared content",
    "当前会话": "The current session",
    "%1（只共享这一个会话）": "%1 (only this session is shared)",
    "发送邀请": "Send invite",
    "你还没有加入任何团队。远程协助只在同一个团队的成员之间进行——先去「团队」里建一个团队、把对方加进来。":
        "You are not in any team yet. Remote assist only works between members of the same team — "
        "create a team under \"Team\" first and add the other person to it.",
    "这些团队里还没有别的成员（或者成员还没接受邀请）。协助只能在同一个团队的成员之间进行。":
        "These teams have no other members yet (or the members have not accepted their invite). "
        "Assist only works between members of the same team.",
    "团队成员 #%1": "Team member #%1",
    "（未命名的成员）": "(unnamed member)",
    "（这个团队里没有其他成员）": "(this team has no other members)",
    "请先选择团队与协助人。": "Pick a team and a helper first.",
    "邀请已发出，正在等对方接受……对方接受之后，这个会话就会开始共享（tab 上会显示正在协助）。":
        "Invite sent, waiting for them to accept… once they accept, this session starts being shared "
        "(the tab will show that assistance is in progress).",
    "取消邀请": "Cancel invite",
    "取消": "Cancel",
    "对方拒绝了这次协助请求。": "They declined this assist request.",

    # ---------- AssistProtocol：结束原因 ----------
    "主人结束了协助": "The owner ended the assist session",
    "协助方结束了协助": "The helper ended the assist session",
    "对方离开了协助会话": "The other side left the assist session",
    "主人断开了连接": "The owner disconnected",
    "协助请求被拒绝": "The assist request was declined",
    "协助会话已超时": "The assist session timed out",

    # ---------- AuditLogDialog：审计 · 远程协助 ----------
    "主机指纹": "Host fingerprints",
    "对方": "Peer",
    "方向": "Direction",
    "权限": "Permission",
    "结束": "Ended",
    "筛选：对方 / 共享内容 / 结束原因": "Filter: peer / shared content / end reason",
    "远程协助记录保存在服务端，登录账号后这里才有内容。":
        "Remote assist records are kept on the server; sign in to see them here.",
    "正在读取…": "Loading…",
    "读取失败：%1": "Failed to load: %1",
    "未接受": "Not accepted",
    "我协助他人": "I assisted someone",
    "他人协助我": "Someone assisted me",
    "（未标注）": "(not labelled)",
    "还没有远程协助记录。": "No remote assist records yet.",
    "共 %1 条记录。": "%1 record(s).",
    "共 %1 条记录，当前筛选出 %2 条。": "%1 record(s), %2 matching the current filter.",
    # 只读/可操作 已在上面 AssistViewerSession 那一节给过。审计页里的「可操作」
    # 是**同一源文、另一个上下文**，fill_all 要求显式给一条带上下文的键
    # （不然它会报"词典里缺这一条"）——译文一样，但要写出来表示"确认过了"。
    ("AuditLogDialog", "可操作"): "Can operate",


    # ---------- 消息中心 ----------
    "协助": "Assist",
    "一个会话（对方没有标注是哪个）": "a session (the other side did not say which one)",

    # ---------- SessionWindow：共享入口与常驻标记 ----------
    "协助中": "Assisting",
    "共享会话": "Share session",
    "目前只有本地终端与 SSH 会话可以共享。远程桌面的共享（转播画面）还没做。":
        "For now only local terminals and SSH sessions can be shared. Sharing remote desktops "
        "(relaying the picture) is not implemented yet.",
    "远程协助需要登录账号：对方的身份与团队关系都由服务端校验。请先在「账号与同步」里登录。":
        "Remote assist needs a signed-in account: identities and team membership are verified by the "
        "server. Sign in under \"Account & sync\" first.",
    "已经有一个会话正在共享中。同时只能共享一个会话，先停止那一个。":
        "A session is already being shared. Only one at a time — stop that one first.",
    "共享出错：%1": "Sharing failed: %1",
    "正在被协助 · 对方操作中": "Being assisted · they are operating",
    "正在被协助 · 只读": "Being assisted · view only",
    "正在被协助 · 对方未连接": "Being assisted · they are offline",
    "协助邀请保存在服务端，需要先登录账号。": "Assist invites are kept on the server; sign in first.",
    "读取邀请失败：%1": "Failed to load invites: %1",
    "现在没有待处理的协助邀请（可能已经过期，或者对方已经撤回了）。":
        "There is no pending assist invite right now (it may have expired, or the other side withdrew it).",
    "还有 %1 条更早的协助邀请。这个版本同时只能处理一条协助会话，处理完这一条再看下一张。":
        "There are %1 older assist invites. This version handles one assist session at a time — "
        "deal with this one first.",
    "有人请你协助": "Someone is asking for your help",
    "你正在共享自己的会话，先停止共享再来协助别人。":
        "You are already sharing your own session; stop sharing before assisting someone else.",
    "共享的会话已关闭": "The shared session was closed",

    # ---------- 设置 · 账号与同步 ----------
    "允许团队成员协助我": "Let team members assist me",
    "关闭时任何人都不能请你协助（包括已经拿到邀请链接的人）":
        "When off, nobody can ask you to assist (including invites that are already waiting for your answer)",
    "允许我协助其他成员": "Let me assist other members",
    "关闭后别人也邀请不到你（服务端会在发起邀请那一刻就拒掉）":
        "When off, others cannot invite you either (the server rejects it the moment the invite is sent)",

    # ---------- 其它 ----------
    "尚未登录": "Not signed in yet",
    "会话不存在或已结束": "The session does not exist or has already ended",
    "共享给团队成员…": "Share with team members…",
}

TW = {
    # ---------- 连接层 ----------
    "收到格式不对的协助数据帧": "收到格式不對的協助資料幀",
    "连接已断开": "連線已中斷",
    "长时间没有收到协助服务的消息": "長時間沒有收到協助服務的訊息",
    "协助功能没有配置凭据获取方式": "協助功能沒有設定憑證取得方式",
    "服务器地址无效，无法连接协助服务": "伺服器位址無效，無法連線協助服務",
    "连不上协助服务，正在重试…": "連不上協助服務，正在重試…",
    "协助连接已断开": "協助連線已中斷",
    "协助数据积压过多（对端长时间没响应），已中断本次协助":
        "協助資料積壓過多（對端長時間沒回應），已中斷本次協助",

    # ---------- AssistHost / Viewer ----------
    "协助会话已结束": "協助工作階段已結束",
    "服务端没有返回协助凭据": "伺服端沒有回傳協助憑證",
    "协助已结束": "協助已結束",
    "远程协助": "遠端協助",
    "协助 · %1": "協助 · %1",
    "等待主人连上来": "等待主人連上來",
    "当前只读 · 请让主人开放操作权限": "目前唯讀 · 請讓主人開放操作權限",
    "控制权在主人手里 · 请让主人移交控制权": "控制權在主人手裡 · 請讓主人移交控制權",
    "输入被服务端驳回 · 控制权不在你手里": "輸入被伺服端駁回 · 控制權不在你手裡",
    "可操作 · 控制权在你": "可操作 · 控制權在你",
    "只读": "唯讀",
    "可操作 · 控制权在主人": "可操作 · 控制權在主人",
    " · 正在录制": " · 正在錄製",
    "协助已结束：%1": "協助已結束：%1",

    # ---------- 收到邀请 ----------
    "%1（%2）": "%1（%2）",
    "%1 请求你远程协助": "%1 請求你遠端協助",
    "想共享": "想共享",
    "你能做什么": "你能做什麼",
    "看对方的屏幕，并且**可以操作**（键盘输入会真的进对方机器）。同一时刻只有一方能操作，控制权默认在对方手里。":
        "看對方的螢幕，並且**可以操作**（鍵盤輸入會真的進對方機器）。同一時刻只有一方能操作，控制權預設在對方手裡。",
    "只能看对方的屏幕，无法输入。": "只能看對方的螢幕，無法輸入。",
    "对方随时可以结束共享，也可以收回操作权限。": "對方隨時可以結束共享，也可以收回操作權限。",
    "拒绝": "拒絕",
    "接受并加入": "接受並加入",

    # ---------- 发起邀请 ----------
    "邀请远程协助": "邀請遠端協助",
    "团队": "團隊",
    "请谁协助": "請誰協助",
    "对方可以做什么": "對方可以做什麼",
    "只能看": "只能看",
    "可以操作": "可以操作",
    "共享内容": "共享內容",
    "当前会话": "目前的工作階段",
    "%1（只共享这一个会话）": "%1（只共享這一個工作階段）",
    "发送邀请": "傳送邀請",
    "你还没有加入任何团队。远程协助只在同一个团队的成员之间进行——先去「团队」里建一个团队、把对方加进来。":
        "你還沒有加入任何團隊。遠端協助只在同一個團隊的成員之間進行——先去「團隊」裡建一個團隊、把對方加進來。",
    "这些团队里还没有别的成员（或者成员还没接受邀请）。协助只能在同一个团队的成员之间进行。":
        "這些團隊裡還沒有別的成員（或者成員還沒接受邀請）。協助只能在同一個團隊的成員之間進行。",
    "团队成员 #%1": "團隊成員 #%1",
    "（未命名的成员）": "（未命名的成員）",
    "（这个团队里没有其他成员）": "（這個團隊裡沒有其他成員）",
    "请先选择团队与协助人。": "請先選擇團隊與協助人。",
    "邀请已发出，正在等对方接受……对方接受之后，这个会话就会开始共享（tab 上会显示正在协助）。":
        "邀請已送出，正在等對方接受……對方接受之後，這個工作階段就會開始共享（tab 上會顯示正在協助）。",
    "取消邀请": "取消邀請",
    "取消": "取消",
    "对方拒绝了这次协助请求。": "對方拒絕了這次協助請求。",

    # ---------- 结束原因 ----------
    "主人结束了协助": "主人結束了協助",
    "协助方结束了协助": "協助方結束了協助",
    "对方离开了协助会话": "對方離開了協助工作階段",
    "主人断开了连接": "主人中斷了連線",
    "协助请求被拒绝": "協助請求被拒絕",
    "协助会话已超时": "協助工作階段已逾時",

    # ---------- 审计 ----------
    "主机指纹": "主機指紋",
    "对方": "對方",
    "方向": "方向",
    "权限": "權限",
    "结束": "結束",
    "筛选：对方 / 共享内容 / 结束原因": "篩選：對方 / 共享內容 / 結束原因",
    "远程协助记录保存在服务端，登录账号后这里才有内容。":
        "遠端協助記錄儲存在伺服端，登入帳號後這裡才有內容。",
    "正在读取…": "正在讀取…",
    "读取失败：%1": "讀取失敗：%1",
    "未接受": "未接受",
    "我协助他人": "我協助他人",
    "他人协助我": "他人協助我",
    "（未标注）": "（未標註）",
    "还没有远程协助记录。": "還沒有遠端協助記錄。",
    "共 %1 条记录。": "共 %1 筆記錄。",
    "共 %1 条记录，当前筛选出 %2 条。": "共 %1 筆記錄，目前篩選出 %2 筆。",

    # ---------- 消息中心 ----------
    "协助": "協助",
    "一个会话（对方没有标注是哪个）": "一個工作階段（對方沒有標註是哪個）",

    # ---------- SessionWindow ----------
    "协助中": "協助中",
    "共享会话": "共享工作階段",
    "目前只有本地终端与 SSH 会话可以共享。远程桌面的共享（转播画面）还没做。":
        "目前只有本機終端機與 SSH 工作階段可以共享。遠端桌面的共享（轉播畫面）還沒做。",
    "远程协助需要登录账号：对方的身份与团队关系都由服务端校验。请先在「账号与同步」里登录。":
        "遠端協助需要登入帳號：對方的身分與團隊關係都由伺服端驗證。請先在「帳號與同步」裡登入。",
    "已经有一个会话正在共享中。同时只能共享一个会话，先停止那一个。":
        "已經有一個工作階段正在共享中。同時只能共享一個工作階段，先停止那一個。",
    "共享出错：%1": "共享出錯：%1",
    "正在被协助 · 对方操作中": "正在被協助 · 對方操作中",
    "正在被协助 · 只读": "正在被協助 · 唯讀",
    "正在被协助 · 对方未连接": "正在被協助 · 對方未連線",
    "协助邀请保存在服务端，需要先登录账号。": "協助邀請儲存在伺服端，需要先登入帳號。",
    "读取邀请失败：%1": "讀取邀請失敗：%1",
    "现在没有待处理的协助邀请（可能已经过期，或者对方已经撤回了）。":
        "現在沒有待處理的協助邀請（可能已經過期，或者對方已經撤回了）。",
    "还有 %1 条更早的协助邀请。这个版本同时只能处理一条协助会话，处理完这一条再看下一张。":
        "還有 %1 筆更早的協助邀請。這個版本同時只能處理一條協助工作階段，處理完這一個再看下一張。",
    "有人请你协助": "有人請你協助",
    "你正在共享自己的会话，先停止共享再来协助别人。":
        "你正在共享自己的工作階段，先停止共享再來協助別人。",
    "共享的会话已关闭": "共享的工作階段已關閉",

    # ---------- 设置 ----------
    "允许团队成员协助我": "允許團隊成員協助我",
    "关闭时任何人都不能请你协助（包括已经拿到邀请链接的人）":
        "關閉時任何人都不能請你協助（包括已經在等你回應的邀請）",
    "允许我协助其他成员": "允許我協助其他成員",
    "关闭后别人也邀请不到你（服务端会在发起邀请那一刻就拒掉）":
        "關閉後別人也邀請不到你（伺服端會在發起邀請那一刻就拒絕）",

    # ---------- 其它 ----------
    "尚未登录": "尚未登入",
    "会话不存在或已结束": "工作階段不存在或已結束",
    "共享给团队成员…": "共享給團隊成員…",
}
