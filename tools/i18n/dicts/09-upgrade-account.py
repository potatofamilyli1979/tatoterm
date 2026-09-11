"""第九批：升级 / 账号（升级对话框、安装器、更新服务、账号同步、冲突、审计日志、
关闭会话、快捷键录入、通用页新增项）。

EN 逐条手写；TW 只写要在 opencc s2twp 底稿之上覆盖的台湾用语
（帳號/登入/伺服器/驗證/簽章/雲端/瀏覽器/遠端…）。

`接受`/`拒绝` 在消息中心是按钮、在审计日志是结果值，这里用带上下文的键区分。
"""

EN = {
    # ---------- AccountSyncDialog ----------
    "账号": "Account",

    # ---------- AccountSyncPanel ----------
    "从未同步": "Never synced",
    "刚刚同步完成": "Just synced",
    "上次完成：%1 分钟前": "Last completed: %1 min ago",
    "上次完成：%1 小时前": "Last completed: %1 h ago",
    "上次完成：%1": "Last completed: %1",
    "同步服务器": "Sync server",
    "登录后同步连接与知识库": "Sign in to sync connections and your knowledge base",
    "未登录一切照常可用，改动排在本地。密码与私钥口令始终不上传。":
        "Everything works without signing in; changes are queued locally. "
        "Passwords and private key passphrases are never uploaded.",
    "检测中…": "Checking…",
    "邮箱": "Email",
    "密码": "Password",
    "显示": "Show",
    "保持登录": "Stay signed in",
    "登录": "Sign in",
    "还没有账号": "Don't have an account?",
    "在浏览器中注册": "Register in the browser",
    "注册在网页里完成；注册好回到这里登录即可。":
        "Registration happens on the website; come back here and sign in when you are done.",
    "退出": "Sign out",
    "立即同步": "Sync now",
    "登录失败，请检查邮箱/密码": "Sign-in failed; check the email address and password",
    "已连通": "Connected",
    "无法连接": "Cannot connect",
    "正在同步…": "Syncing…",
    "连接 · %1 条待同步": "Connections · %1 pending",
    "连接 · 已全部同步": "Connections · all synced",
    "请输入邮箱和密码": "Please enter the email address and password",
    "登录中…": "Signing in…",
    "隐藏": "Hide",

    # ---------- AuditLogDialog ----------
    "审计日志": "Audit log",
    "时间": "Time",
    "主机": "Host",
    "协议": "Protocol",
    "旧指纹": "Old fingerprint",
    "新指纹": "New fingerprint",
    "结果": "Result",
    ("AuditLogDialog", "接受"): "Accepted",
    ("AuditLogDialog", "拒绝"): "Rejected",

    # ---------- CloseSessionsDialog ----------
    "关闭窗口": "Close window",
    "以下连接仍处于活动状态。勾选的会在关闭窗口时断开；取消勾选的 SSH/本地终端会保留在后台继续运行(远程桌面协议必须断开，不能保留)。":
        "These connections are still active. Checked ones are disconnected when you close the window; "
        "unchecked SSH/local terminal sessions keep running in the background "
        "(remote desktop protocols must be disconnected and cannot be kept).",
    "[%1] %2 (远程桌面，必须断开)": "[%1] %2 (remote desktop, must be disconnected)",

    # ---------- ConflictDialog ----------
    "同步冲突": "Sync conflict",
    "%1 处冲突需要确认": "%1 conflicts need your decision",
    "云端与本机在上次同步后都发生了修改，云端版本已经生效。选择保留云端的结果，还是改回本机版本(下次同步会把它推回服务端)。":
        "Both the cloud and this device changed since the last sync, and the cloud version is now in "
        "effect. Choose whether to keep the cloud result or restore the local version "
        "(the next sync will push it back to the server).",
    "本机：%1": "Local: %1",
    "云端：%1": "Cloud: %1",
    "保留云端": "Keep cloud",
    "改回本机": "Restore local",
    "全部用云端": "Use cloud for all",
    "全部用本机": "Use local for all",
    "应用所选": "Apply selected",

    # ---------- SettingsGeneralPage ----------
    "自动检查更新": "Check for updates automatically",

    # ---------- ShortcutCaptureDialog ----------
    "编辑快捷键": "Edit shortcut",
    "为「%1」按下新的组合键…": "Press the new key combination for “%1”…",
    "Backspace 清除绑定 · Esc 取消录入": "Backspace clears the binding · Esc cancels recording",

    # ---------- UpdateInstaller ----------
    "建不了下载目录：%1": "Cannot create the download folder: %1",
    "写不了下载文件：%1": "Cannot write the downloaded file: %1",
    "下载失败：%1": "Download failed: %1",
    "文件校验不一致（下载可能不完整或已损坏），请重试":
        "The file checksum does not match (the download may be incomplete or corrupted); please try again",
    "签名校验失败，已拒绝安装。这个安装包不是由 TatoTerm 发布者签名的。":
        "Signature verification failed, installation refused. "
        "This package was not signed by the TatoTerm publisher.",
    "保存下载文件失败": "Cannot save the downloaded file",
    "开发构建不能自动安装，安装包在：%1":
        "Development builds cannot install automatically; the package is at: %1",
    "找不到当前运行的 AppImage 文件": "Cannot find the running AppImage file",
    "没有权限写入 %1，请手动用新文件替换：%2":
        "No permission to write %1; replace it manually with the new file: %2",
    "替换 %1 失败，请手动用新文件替换：%2":
        "Could not replace %1; replace it manually with the new file: %2",
    "安装程序异常退出": "The installer exited unexpectedly",
    "没有获得安装授权，已取消": "Installation was not authorized; canceled",
    "安装失败（退出码 %1）：%2": "Installation failed (exit code %1): %2",
    "启动安装程序失败（没有 pkexec？）": "Cannot start the installer (is pkexec missing?)",

    # ---------- UpdateService ----------
    "服务器返回 %1%2": "The server returned %1%2",
    "服务器返回的内容无法解析": "The server response could not be parsed",
    "服务器返回的升级信息不完整": "The upgrade information from the server is incomplete",

    # ---------- UpgradeDialog ----------
    "升级": "Upgrade",
    "这份构建没有内置升级签名公钥，无法校验安装包，只能用浏览器下载":
        "This build has no upgrade signing public key built in, so the package cannot be verified; "
        "download it in the browser instead",
    "开发构建不能自动安装，将用浏览器下载安装包":
        "Development builds cannot install automatically; the package will be downloaded in the browser",
    "当前 %1": "Current %1",
    "必须升级": "Required",
    "新版本": "New version",
    "测试版": "Beta",
    "%1 发布": "Released %1",
    "Ed25519 签名": "Ed25519 signature",
    "上次检查 %1": "Last checked %1",
    "尚未检查过": "Never checked",
    "更新说明": "Release notes",
    "这一版没有写更新说明。": "No release notes were written for this version.",
    "当前版本已不再受支持，需要升级后继续使用":
        "This version is no longer supported; upgrade to keep using the app",
    "\\n下载地址：%1": "\\nDownload link: %1",
    "跳过此版本": "Skip this version",
    "下载": "Download",
    "已取消下载": "Download canceled",
    "下载后会先校验签名，再安装": "After downloading, the signature is verified first and then it installs",
    "正在下载…": "Downloading…",
    "下载中…": "Downloading…",
    "正在校验签名…": "Verifying signature…",
    "校验中…": "Verifying…",
    "已下载并通过签名校验 · 安装时需要系统授权":
        "Downloaded and signature verified · installing requires system authorization",
    "已下载并通过签名校验": "Downloaded and signature verified",
    "稍后": "Later",
    "安装": "Install",
    "正在安装 · 请勿关闭窗口": "Installing · do not close the window",
    "安装中…": "Installing…",
    "%1 已安装 · 重启后生效": "%1 installed · takes effect after a restart",
    "稍后重启": "Restart later",
    "重启应用": "Restart app",
    "用浏览器下载": "Download in the browser",
    "重试": "Retry",
    "打不开浏览器，请手动复制下载地址：\\n%1":
        "Could not open the browser; copy the download link manually:\\n%1",
}

TW = {
    # ---------- AccountSyncDialog ----------
    "账号": "帳號",

    # ---------- AccountSyncPanel ----------
    "从未同步": "從未同步", "刚刚同步完成": "剛剛同步完成",
    "上次完成：%1 分钟前": "上次完成：%1 分鐘前", "上次完成：%1 小时前": "上次完成：%1 小時前",
    "同步服务器": "同步伺服器",
    "登录后同步连接与知识库": "登入後同步連線與知識庫",
    "未登录一切照常可用，改动排在本地。密码与私钥口令始终不上传。":
        "未登入時一切照常可用，改動會排在本地。密碼與私鑰密語始終不會上傳。",
    "检测中…": "檢查中…", "邮箱": "電子郵件", "密码": "密碼",
    "显示": "顯示", "隐藏": "隱藏", "保持登录": "保持登入", "登录": "登入",
    "还没有账号": "還沒有帳號", "在浏览器中注册": "在瀏覽器註冊",
    "注册在网页里完成；注册好回到这里登录即可。":
        "註冊在網頁完成；註冊好回到這裡登入即可。",
    "退出": "登出", "登录失败，请检查邮箱/密码": "登入失敗，請檢查電子郵件/密碼",
    "已连通": "已連線", "无法连接": "無法連線", "正在同步…": "正在同步…",
    "连接 · %1 条待同步": "連線 · %1 項待同步", "连接 · 已全部同步": "連線 · 已全部同步",
    "请输入邮箱和密码": "請輸入電子郵件與密碼", "登录中…": "登入中…",

    # ---------- AuditLogDialog ----------
    "审计日志": "稽核日誌", "时间": "時間", "旧指纹": "舊指紋", "新指纹": "新指紋",
    "结果": "結果",

    # ---------- CloseSessionsDialog ----------
    "关闭窗口": "關閉視窗",
    "以下连接仍处于活动状态。勾选的会在关闭窗口时断开；取消勾选的 SSH/本地终端会保留在后台继续运行(远程桌面协议必须断开，不能保留)。":
        "以下連線仍在使用中。勾選的會在關閉視窗時中斷；取消勾選的 SSH/本機終端機工作階段會保留在背景繼續執行"
        "（遠端桌面通訊協定必須中斷，無法保留）。",
    "[%1] %2 (远程桌面，必须断开)": "[%1] %2（遠端桌面，必須中斷）",

    # ---------- ConflictDialog ----------
    "同步冲突": "同步衝突", "%1 处冲突需要确认": "有 %1 處衝突需要確認",
    "云端与本机在上次同步后都发生了修改，云端版本已经生效。选择保留云端的结果，还是改回本机版本(下次同步会把它推回服务端)。":
        "雲端與本機在上次同步後都發生了修改，雲端版本已經生效。選擇保留雲端的結果，還是改回本機版本"
        "（下次同步會把它推回伺服器）。",
    "本机：%1": "本機：%1", "云端：%1": "雲端：%1", "保留云端": "保留雲端",
    "改回本机": "改回本機", "全部用云端": "全部用雲端", "全部用本机": "全部用本機",
    "应用所选": "套用選取的項目",

    # ---------- SettingsGeneralPage ----------
    "自动检查更新": "自動檢查更新",

    # ---------- ShortcutCaptureDialog ----------
    "编辑快捷键": "編輯快速鍵", "为「%1」按下新的组合键…": "為「%1」按下新的組合鍵…",

    # ---------- UpdateInstaller ----------
    "建不了下载目录：%1": "無法建立下載目錄：%1",
    "写不了下载文件：%1": "無法寫入下載檔案：%1", "下载失败：%1": "下載失敗：%1",
    "文件校验不一致（下载可能不完整或已损坏），请重试":
        "檔案驗證不一致（下載可能不完整或已損毀），請重試",
    "签名校验失败，已拒绝安装。这个安装包不是由 TatoTerm 发布者签名的。":
        "簽章驗證失敗，已拒絕安裝。這個安裝套件不是由 TatoTerm 發行者簽署的。",
    "保存下载文件失败": "儲存下載檔案失敗",
    "开发构建不能自动安装，安装包在：%1": "開發版本無法自動安裝，安裝套件在：%1",
    "找不到当前运行的 AppImage 文件": "找不到目前執行中的 AppImage 檔案",
    "没有权限写入 %1，请手动用新文件替换：%2": "沒有權限寫入 %1，請手動用新檔案取代：%2",
    "替换 %1 失败，请手动用新文件替换：%2": "取代 %1 失敗，請手動用新檔案取代：%2",
    "安装程序异常退出": "安裝程式異常結束",
    "没有获得安装授权，已取消": "未取得安裝授權，已取消",
    "安装失败（退出码 %1）：%2": "安裝失敗（結束代碼 %1）：%2",
    "启动安装程序失败（没有 pkexec？）": "啟動安裝程式失敗（沒有 pkexec？）",

    # ---------- UpdateService ----------
    "服务器返回 %1%2": "伺服器傳回 %1%2",
    "服务器返回的内容无法解析": "伺服器傳回的內容無法解析",
    "服务器返回的升级信息不完整": "伺服器傳回的升級資訊不完整",

    # ---------- UpgradeDialog ----------
    "升级": "升級",
    "这份构建没有内置升级签名公钥，无法校验安装包，只能用浏览器下载":
        "這個版本沒有內建升級簽章公開金鑰，無法驗證安裝套件，只能用瀏覽器下載",
    "开发构建不能自动安装，将用浏览器下载安装包":
        "開發版本無法自動安裝，將用瀏覽器下載安裝套件",
    "当前 %1": "目前 %1", "必须升级": "必須升級", "测试版": "測試版",
    "%1 发布": "%1 發布", "Ed25519 签名": "Ed25519 簽章",
    "上次检查 %1": "上次檢查 %1", "尚未检查过": "尚未檢查過",
    "更新说明": "更新說明",
    "这一版没有写更新说明。": "這個版本沒有寫更新說明。",
    "当前版本已不再受支持，需要升级后继续使用":
        "目前版本已不再受支援，需要升級後才能繼續使用",
    "\\n下载地址：%1": "\\n下載連結：%1", "跳过此版本": "略過此版本",
    "下载": "下載", "已取消下载": "已取消下載",
    "下载后会先校验签名，再安装": "下載後會先驗證簽章，再進行安裝",
    "正在下载…": "正在下載…", "下载中…": "下載中…",
    "正在校验签名…": "正在驗證簽章…", "校验中…": "驗證中…",
    "已下载并通过签名校验 · 安装时需要系统授权": "已下載並通過簽章驗證 · 安裝時需要系統授權",
    "已下载并通过签名校验": "已下載並通過簽章驗證",
    "稍后": "稍後", "安装": "安裝",
    "正在安装 · 请勿关闭窗口": "正在安裝 · 請勿關閉視窗", "安装中…": "安裝中…",
    "%1 已安装 · 重启后生效": "%1 已安裝 · 重新啟動後生效",
    "稍后重启": "稍後重新啟動", "重启应用": "重新啟動應用程式",
    "用浏览器下载": "用瀏覽器下載", "重试": "重試",
    "打不开浏览器，请手动复制下载地址：\\n%1": "打不開瀏覽器，請手動複製下載連結：\\n%1",
}
