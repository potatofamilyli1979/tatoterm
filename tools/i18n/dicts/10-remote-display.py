"""第十批：远程桌面（SPICE 共享目录/USB 重定向、RDP 指纹确认、VNC、浮动工具条、
终端粘贴确认）。

EN 逐条手写；TW 只写要在 opencc s2twp 底稿之上覆盖的台湾用语
（憑證/裝置/重新導向/對應/唯讀/連線…）。
"""

EN = {
    # ---------- FloatingToolbar ----------
    "全屏": "Full screen",
    "断开": "Disconnect",

    # ---------- RdpSession ----------
    "主机指纹已变化": "Host fingerprint changed",
    "“%1:%2”的证书指纹跟之前记录的不一样，可能是主机重装了系统，也可能存在中间人攻击。":
        "The certificate fingerprint of “%1:%2” differs from the one recorded earlier. "
        "The host may have been reinstalled, or there may be a man-in-the-middle attack.",
    "旧指纹：%1\\n新指纹：%2": "Old fingerprint: %1\\nNew fingerprint: %2",
    "拒绝": "Reject",
    "接受并更新": "Accept and update",
    "确认信任新指纹": "Confirm trusting the new fingerprint",
    "确定要信任这个新指纹并继续连接吗？这次决定会被记录到本地审计日志。":
        "Trust this new fingerprint and continue connecting? "
        "This decision will be recorded in the local audit log.",

    # ---------- RdpWorker ----------
    "初始化 FreeRDP 连接上下文失败": "Cannot initialize the FreeRDP connection context",
    "\\n（设置里把 RDP 安全层强制成了「%1」。这台服务器可能不接受，改回「自动协商」再试一次。）":
        "\\n(The RDP security layer is forced to “%1” in settings. This server may not accept it; "
        "set it back to “Negotiate” and try again.)",

    # ---------- SharedFolderDialog ----------
    "本地目录映射": "Local folder mapping",
    "选一个本地目录映射给云电脑——虚拟机那边要装了对应的 agent"
    "(Windows 是 spice-webdavd,Linux 客户机一般靠 gvfs 的 dav 后端)"
    "才能看到,具体挂载点/盘符由虚拟机系统自己决定。\\n\\n"
    "改了共享目录之后,虚拟机那边已经挂载好的网络驱动器不一定会自动刷新出新内容"
    "——先试试在虚拟机里断开再重新连接一下这个驱动器/挂载点。":
        "Choose a local folder to map to the cloud PC — the guest needs the matching agent "
        "(spice-webdavd on Windows; Linux guests usually rely on the gvfs dav backend) to see it, "
        "and the mount point or drive letter is decided by the guest OS itself.\\n\\n"
        "After you change the shared folder, a network drive that is already mounted in the guest "
        "may not pick up new content automatically — try disconnecting and reconnecting that "
        "drive/mount point inside the guest first.",
    "尚未选择目录": "No folder selected yet",
    "浏览...": "Browse...",
    "只读(推荐——避免虚拟机直接改宿主机文件)":
        "Read-only (recommended — keeps the guest from changing host files directly)",
    "停止共享": "Stop sharing",
    "开始共享": "Start sharing",
    "选择要映射的目录": "Choose the folder to map",
    "请先选一个目录。": "Please choose a folder first.",
    "目录映射通道还没建立(取决于虚拟机侧是否支持,不受这边控制;"
    "配置了目录之后仍然可以点\"开始共享\",通道建立后会自动生效)。":
        "The folder-mapping channel is not established yet (it depends on guest-side support and is "
        "not under our control; after configuring a folder you can still click \"Start sharing\" and "
        "it takes effect once the channel is up).",
    "当前没有共享任何目录。": "No folder is currently shared.",
    "正在共享: %1(%2)——具体虚拟机那边有没有真的挂载成功,需要到虚拟机里确认。":
        "Sharing: %1 (%2) — whether it is really mounted on the guest has to be confirmed inside "
        "the guest.",
    "只读": "Read-only",
    "可写": "Read-write",

    # ---------- SpiceClient ----------
    "USB 设备": "USB device",
    "未知原因": "Unknown reason",
    "spice_session_connect() 直接返回失败(参数不对或会话已在连接中)":
        "spice_session_connect() failed outright (bad parameters, or the session is already connecting)",
    "未知 USB 设备": "Unknown USB device",
    "虚拟机侧没有空闲的 USB 重定向通道": "No free USB redirection channel on the guest side",

    # ---------- SpiceSession ----------
    "USB 重定向": "USB redirection",
    "目录映射": "Folder mapping",

    # ---------- SpiceView ----------
    "相对鼠标模式 · 按 Ctrl+Alt 退出": "Relative mouse mode · press Ctrl+Alt to exit",

    # ---------- TermWidget ----------
    "粘贴确认": "Confirm paste",
    "即将粘贴 %1 行内容，确定要粘贴吗？": "About to paste %1 lines. Paste anyway?",

    # ---------- UsbRedirectDialog ----------
    "USB 设备重定向": "USB device redirection",
    ("UsbRedirectDialog", "连接"): "Connect",
    "当前连接不支持 USB 重定向(未连接,或者这份客户端没有编译 usbredir 支持)。":
        "The current connection does not support USB redirection (not connected, or this client "
        "was built without usbredir support).",
    "没有检测到可重定向的 USB 设备(键盘/鼠标等已经被系统占用的输入设备通常不会出现在这里)。":
        "No redirectable USB device was found (input devices such as keyboards and mice are "
        "usually claimed by the system and do not show up here).",
    "双击设备,或选中后点下面的按钮,把它重定向给云电脑。":
        "Double-click a device, or select one and click the button below, to redirect it to the cloud PC.",
    "[已连接] ": "[connected] ",
    "[暂不可用] ": "[unavailable] ",
    "[已连接]": "[connected]",
    "USB 重定向失败": "USB redirection failed",

    # ---------- VncWorker ----------
    "连接失败(地址不可达、握手失败，或者密码被拒绝)":
        "Connection failed (address unreachable, handshake failed, or password rejected)",
}

TW = {
    # ---------- FloatingToolbar ----------
    "全屏": "全螢幕", "断开": "中斷連線",

    # ---------- RdpSession ----------
    "主机指纹已变化": "主機指紋已變更",
    "“%1:%2”的证书指纹跟之前记录的不一样，可能是主机重装了系统，也可能存在中间人攻击。":
        "「%1:%2」的憑證指紋跟之前記錄的不一樣，可能是主機重裝了系統，也可能存在中間人攻擊。",
    "旧指纹：%1\\n新指纹：%2": "舊指紋：%1\\n新指紋：%2",
    "接受并更新": "接受並更新",
    "确认信任新指纹": "確認信任新指紋",
    "确定要信任这个新指纹并继续连接吗？这次决定会被记录到本地审计日志。":
        "確定要信任這個新指紋並繼續連線嗎？這次決定會被記錄到本機稽核日誌。",

    # ---------- RdpWorker ----------
    "初始化 FreeRDP 连接上下文失败": "無法初始化 FreeRDP 連線內容",
    "\\n（设置里把 RDP 安全层强制成了「%1」。这台服务器可能不接受，改回「自动协商」再试一次。）":
        "\\n（設定裡把 RDP 安全層強制成了「%1」。這台伺服器可能不接受，改回「自動交涉」再試一次。）",

    # ---------- SharedFolderDialog ----------
    "本地目录映射": "本機目錄對應",
    "选一个本地目录映射给云电脑——虚拟机那边要装了对应的 agent"
    "(Windows 是 spice-webdavd,Linux 客户机一般靠 gvfs 的 dav 后端)"
    "才能看到,具体挂载点/盘符由虚拟机系统自己决定。\\n\\n"
    "改了共享目录之后,虚拟机那边已经挂载好的网络驱动器不一定会自动刷新出新内容"
    "——先试试在虚拟机里断开再重新连接一下这个驱动器/挂载点。":
        "選一個本機目錄對應給雲端電腦——虛擬機那邊要裝了對應的 agent"
        "（Windows 是 spice-webdavd，Linux 客機一般靠 gvfs 的 dav 後端）"
        "才能看到，具體掛載點/磁碟代號由虛擬機系統自己決定。\\n\\n"
        "改了分享目錄之後，虛擬機那邊已經掛載好的網路磁碟不一定會自動重新整理出新內容"
        "——先試試在虛擬機裡中斷再重新連線一下這個磁碟/掛載點。",
    "尚未选择目录": "尚未選擇目錄", "浏览...": "瀏覽...",
    "只读(推荐——避免虚拟机直接改宿主机文件)":
        "唯讀（建議——避免虛擬機直接修改主機檔案）",
    "停止共享": "停止分享", "开始共享": "開始分享",
    "选择要映射的目录": "選擇要對應的目錄", "请先选一个目录。": "請先選擇一個目錄。",
    "目录映射通道还没建立(取决于虚拟机侧是否支持,不受这边控制;"
    "配置了目录之后仍然可以点\"开始共享\",通道建立后会自动生效)。":
        "目錄對應通道還沒建立（取決於虛擬機端是否支援，不受這邊控制；"
        "設定了目錄之後仍然可以點「開始分享」，通道建立後會自動生效）。",
    "当前没有共享任何目录。": "目前沒有分享任何目錄。",
    "正在共享: %1(%2)——具体虚拟机那边有没有真的挂载成功,需要到虚拟机里确认。":
        "正在分享：%1（%2）——虛擬機那邊有沒有真的掛載成功，需要到虛擬機裡確認。",
    "只读": "唯讀", "可写": "可寫",

    # ---------- SpiceClient ----------
    "USB 设备": "USB 裝置", "未知原因": "未知原因",
    "spice_session_connect() 直接返回失败(参数不对或会话已在连接中)":
        "spice_session_connect() 直接傳回失敗（參數不對，或工作階段已在連線中）",
    "未知 USB 设备": "未知 USB 裝置",
    "虚拟机侧没有空闲的 USB 重定向通道": "虛擬機端沒有空閒的 USB 重新導向通道",

    # ---------- SpiceSession ----------
    "USB 重定向": "USB 重新導向", "目录映射": "目錄對應",

    # ---------- SpiceView ----------
    "相对鼠标模式 · 按 Ctrl+Alt 退出": "相對滑鼠模式 · 按 Ctrl+Alt 結束",

    # ---------- TermWidget ----------
    "粘贴确认": "貼上確認",
    "即将粘贴 %1 行内容，确定要粘贴吗？": "即將貼上 %1 行內容，確定要貼上嗎？",

    # ---------- UsbRedirectDialog ----------
    "USB 设备重定向": "USB 裝置重新導向",
    "当前连接不支持 USB 重定向(未连接,或者这份客户端没有编译 usbredir 支持)。":
        "目前的連線不支援 USB 重新導向（未連線，或這份用戶端沒有編譯 usbredir 支援）。",
    "没有检测到可重定向的 USB 设备(键盘/鼠标等已经被系统占用的输入设备通常不会出现在这里)。":
        "沒有偵測到可重新導向的 USB 裝置（鍵盤/滑鼠等已被系統佔用的輸入裝置通常不會出現在這裡）。",
    "双击设备,或选中后点下面的按钮,把它重定向给云电脑。":
        "連按兩下裝置，或選取後點下面的按鈕，將它重新導向給雲端電腦。",
    "[已连接] ": "[已連線] ", "[暂不可用] ": "[暫不可用] ", "[已连接]": "[已連線]",
    "USB 重定向失败": "USB 重新導向失敗",

    # ---------- VncWorker ----------
    "连接失败(地址不可达、握手失败，或者密码被拒绝)":
        "連線失敗（位址無法連線、握手失敗，或密碼被拒絕）",
}
