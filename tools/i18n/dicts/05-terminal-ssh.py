"""第五批：终端 / SSH 面板（SftpPanel、SshSession、SshWorker、TerminalSessionBase）。

EN 逐条手写；TW 只写要在 opencc s2twp 底稿之上覆盖的台湾用语。
注意：.ts 里的换行/制表是字面转义（`\\n`、`\\t`），键值必须一致。
"""

EN = {
    # ---------- SftpPanel ----------
    "跟随 cd": "Follow cd",
    "名称": "Name",
    "大小": "Size",
    "修改时间": "Modified",
    "正在读取…": "Loading…",
    "%1 项 · %2": "%1 items · %2",
    "启用 shell 集成": "Enable shell integration",
    "这台远端的 shell 不会主动上报当前目录，所以「跟随 cd」用不了。":
        "This remote shell does not report its current directory, so “Follow cd” is unavailable.",
    "可以由 TatoTerm 往远端 shell 敲一行设置，让它每次提示符都报一次当前目录。\\n\\n"
    "这会改动**这次会话**的 PROMPT_COMMAND（zsh 是 precmd_functions），不写任何文件，"
    "断开就没了。命令以空格开头，多数系统不会进 history。\\n\\n"
    "选「是」之后，以后新建的 SSH 会话也会自动这么做（可以在这个按钮上再点一次关掉）。":
        "TatoTerm can type one line into the remote shell so that its prompt reports the current "
        "directory every time.\\n\\nThis changes the PROMPT_COMMAND of **this session** "
        "(precmd_functions for zsh); nothing is written to disk and it is gone once you disconnect. "
        "The command starts with a space, so most systems keep it out of history.\\n\\n"
        "If you choose Yes, SSH sessions created later will do this automatically too "
        "(click this button again to turn it off).",
    "已偏离": "Detached",
    "这台远端的 shell 没有上报当前目录（需要 OSC 7 或 OSC 3008）。\\n点一下可以启用 shell 集成。":
        "This remote shell is not reporting its current directory (needs OSC 7 or OSC 3008).\\n"
        "Click to enable shell integration.",
    "已偏离终端所在目录，点一下回去（或按 Home）":
        "Moved away from the terminal's directory; click to go back (or press Home)",
    "跟随终端当前目录": "Follow the terminal's current directory",
    "刷新": "Refresh",
    "上传": "Upload",
    "上传文件…": "Upload file…",
    "上传文件夹…": "Upload folder…",
    "新建": "New",
    "新建文件…": "New file…",
    "新建文件夹…": "New folder…",
    "下载…": "Download…",
    "复制路径": "Copy path",
    "其他": "More",
    "在此打开": "Open here",
    "在终端中进入": "Go there in the terminal",
    "重命名…": "Rename…",
    "删除": "Delete",
    "新建文件夹": "New folder",
    "新建文件": "New file",
    "在 %1 下新建：": "Create in %1:",
    "名字不合法": "Invalid name",
    "名字里不能带 /。": "The name cannot contain /.",
    "重命名": "Rename",
    "新名字：": "New name:",
    "要删除目录 %1 以及它里面的**全部内容**吗？\\n\\n这个操作不可撤销，远端没有回收站。":
        "Delete the folder %1 and **everything** inside it?\\n\\n"
        "This cannot be undone; the remote side has no recycle bin.",
    "要删除 %1 吗？\\n\\n这个操作不可撤销，远端没有回收站。":
        "Delete %1?\\n\\nThis cannot be undone; the remote side has no recycle bin.",
    "确认删除": "Confirm deletion",
    "选择要上传的文件夹": "Choose the folder to upload",
    "选择要上传的文件": "Choose the file to upload",
    "下载到哪个目录": "Download to which folder",
    "已经存在": "Already exists",
    "%1 已经存在，要覆盖吗？": "%1 already exists. Overwrite it?",

    # ---------- SshSession ----------
    " · 还有 %1 项": " · %1 more",
    "SFTP 已连接 · v%1": "SFTP connected · v%1",
    "SFTP 不可用：%1": "SFTP unavailable: %1",
    "传输%1": "Transfer %1",
    "远程文件管理\\tCtrl+⇧+B": "Remote file manager\\tCtrl+Shift+B",
    "文件面板放到右侧": "Move the file panel to the right",
    "文件面板放到左侧": "Move the file panel to the left",
    "第一次连接这台主机，无法验证它的身份。\\n\\n指纹：%1\\n\\n要信任并继续吗？":
        "This is the first time you connect to this host, so its identity cannot be verified."
        "\\n\\nFingerprint: %1\\n\\nTrust it and continue?",
    "⚠ 这台主机的指纹**变了**。\\n\\n新指纹：%1\\n\\n"
    "这可能是服务器重装过，也可能是有人在中间冒充它。不确定的话请先跟管理员核对指纹，不要继续。":
        "⚠ This host's fingerprint **has changed**.\\n\\nNew fingerprint: %1\\n\\n"
        "This may mean the server was reinstalled, or that someone is impersonating it. "
        "If you are not sure, check the fingerprint with your administrator first and do not continue.",
    "这台主机换了一种密钥类型，本地记录的是另一种。\\n\\n指纹：%1\\n\\n同样可能是中间人。要继续吗？":
        "This host is using a different key type than the one recorded locally."
        "\\n\\nFingerprint: %1\\n\\nThis may also be a man-in-the-middle. Continue?",
    "无法校验主机指纹。要继续吗？": "The host fingerprint could not be verified. Continue?",
    "主机身份确认": "Host identity confirmation",

    # ---------- SshWorker ----------
    "未知错误": "Unknown error",
    "无法创建 SSH 会话": "Cannot create an SSH session",
    "连接失败：%1": "Connection failed: %1",
    "主机指纹校验出错：%1": "Host fingerprint check error: %1",
    "无法读取服务器公钥：%1": "Cannot read the server public key: %1",
    "用户拒绝了服务器指纹": "The user rejected the server fingerprint",
    "认证失败：%1": "Authentication failed: %1",
    "打开会话通道失败：%1": "Cannot open the session channel: %1",
    "申请 pty 失败：%1": "Cannot request a pty: %1",
    "启动 shell 失败：%1": "Cannot start the shell: %1",
    "无法创建 SFTP 通道：%1": "Cannot create the SFTP channel: %1",
    "SFTP 初始化失败：%1": "SFTP initialization failed: %1",
    "已取消": "Canceled",
    "新建目录 %1 失败：%2": "Cannot create the folder %1: %2",
    "新建文件 %1 失败：%2": "Cannot create the file %1: %2",
    "重命名 %1 失败：%2": "Cannot rename %1: %2",
    "删除 %1 失败：%2": "Cannot delete %1: %2",
    "删除目录 %1 失败：%2": "Cannot delete the folder %1: %2",
    "失败": "Failed",
    "打不开目录 %1：%2": "Cannot open the folder %1: %2",
    "建不了本地目录 %1": "Cannot create the local folder %1",
    "建不了远端目录 %1：%2": "Cannot create the remote folder %1: %2",
    "打不开本地文件 %1：%2": "Cannot open the local file %1: %2",
    "打不开远端文件 %1：%2": "Cannot open the remote file %1: %2",
    "写不了本地文件 %1：%2": "Cannot write the local file %1: %2",
    "读本地文件失败：%1": "Cannot read the local file: %1",
    "写远端文件失败：%1": "Cannot write the remote file: %1",
    "读远端文件失败：%1": "Cannot read the remote file: %1",
    "写本地文件失败：%1": "Cannot write the local file: %1",
    "已中断": "Interrupted",

    # ---------- TerminalSessionBase ----------
    "会话已结束": "Session ended",
    "重连": "Reconnect",
    "关闭": "Close",
    "复制\\t%1": "Copy\\t%1",
    "粘贴\\t%1": "Paste\\t%1",
    "保存到知识库": "Save to the knowledge base",
}

TW = {
    # ---------- SftpPanel ----------
    "名称": "名稱", "修改时间": "修改時間", "正在读取…": "讀取中…",
    "启用 shell 集成": "啟用 shell 整合", "跟随 cd": "跟隨 cd",
    "这台远端的 shell 不会主动上报当前目录，所以「跟随 cd」用不了。":
        "這台遠端的 shell 不會主動回報目前目錄，所以「跟隨 cd」無法使用。",
    "可以由 TatoTerm 往远端 shell 敲一行设置，让它每次提示符都报一次当前目录。\\n\\n"
    "这会改动**这次会话**的 PROMPT_COMMAND（zsh 是 precmd_functions），不写任何文件，"
    "断开就没了。命令以空格开头，多数系统不会进 history。\\n\\n"
    "选「是」之后，以后新建的 SSH 会话也会自动这么做（可以在这个按钮上再点一次关掉）。":
        "可以由 TatoTerm 往遠端 shell 送一行設定，讓它每次提示字元都回報一次目前目錄。\\n\\n"
        "這會改動**這次工作階段**的 PROMPT_COMMAND（zsh 是 precmd_functions），不寫入任何檔案，"
        "中斷連線就沒了。指令以空格開頭，多數系統不會寫進 history。\\n\\n"
        "選「是」之後，以後新建的 SSH 工作階段也會自動這麼做（可以在這個按鈕上再點一次關掉）。",
    "已偏离": "已偏離",
    "这台远端的 shell 没有上报当前目录（需要 OSC 7 或 OSC 3008）。\\n点一下可以启用 shell 集成。":
        "這台遠端的 shell 沒有回報目前目錄（需要 OSC 7 或 OSC 3008）。\\n點一下可以啟用 shell 整合。",
    "已偏离终端所在目录，点一下回去（或按 Home）":
        "已偏離終端機所在目錄，點一下回去（或按 Home）",
    "跟随终端当前目录": "跟隨終端機目前目錄",
    "刷新": "重新整理", "上传": "上傳", "上传文件…": "上傳檔案…", "上传文件夹…": "上傳資料夾…",
    "新建": "新增", "新建文件…": "新增檔案…", "新建文件夹…": "新增資料夾…",
    "下载…": "下載…", "复制路径": "複製路徑", "在此打开": "在此開啟",
    "在终端中进入": "在終端機中進入", "重命名…": "重新命名…", "删除": "刪除",
    "新建文件夹": "新增資料夾", "新建文件": "新增檔案", "在 %1 下新建：": "在 %1 底下新增：",
    "名字不合法": "名稱不合法", "名字里不能带 /。": "名稱裡不能有 /。",
    "重命名": "重新命名", "新名字：": "新名稱：",
    "要删除目录 %1 以及它里面的**全部内容**吗？\\n\\n这个操作不可撤销，远端没有回收站。":
        "要刪除資料夾 %1 以及裡面的**全部內容**嗎？\\n\\n這個操作無法復原，遠端沒有垃圾桶。",
    "要删除 %1 吗？\\n\\n这个操作不可撤销，远端没有回收站。":
        "要刪除 %1 嗎？\\n\\n這個操作無法復原，遠端沒有垃圾桶。",
    "确认删除": "確認刪除", "选择要上传的文件夹": "選擇要上傳的資料夾",
    "选择要上传的文件": "選擇要上傳的檔案", "下载到哪个目录": "下載到哪個目錄",
    "已经存在": "已經存在", "%1 已经存在，要覆盖吗？": "%1 已經存在，要覆寫嗎？",

    # ---------- SshSession ----------
    " · 还有 %1 项": " · 還有 %1 項", "SFTP 已连接 · v%1": "SFTP 已連線 · v%1",
    "SFTP 不可用：%1": "SFTP 無法使用：%1", "传输%1": "傳輸%1",
    "远程文件管理\\tCtrl+⇧+B": "遠端檔案管理\\tCtrl+Shift+B",
    "文件面板放到右侧": "檔案面板放到右側", "文件面板放到左侧": "檔案面板放到左側",
    "第一次连接这台主机，无法验证它的身份。\\n\\n指纹：%1\\n\\n要信任并继续吗？":
        "第一次連線這台主機，無法驗證它的身分。\\n\\n指紋：%1\\n\\n要信任並繼續嗎？",
    "⚠ 这台主机的指纹**变了**。\\n\\n新指纹：%1\\n\\n"
    "这可能是服务器重装过，也可能是有人在中间冒充它。不确定的话请先跟管理员核对指纹，不要继续。":
        "⚠ 這台主機的指紋**變了**。\\n\\n新指紋：%1\\n\\n"
        "這可能是伺服器重裝過，也可能是有人在中間冒充它。不確定的話請先跟管理員核對指紋，不要繼續。",
    "这台主机换了一种密钥类型，本地记录的是另一种。\\n\\n指纹：%1\\n\\n同样可能是中间人。要继续吗？":
        "這台主機換了另一種金鑰類型，本機記錄的是另一種。\\n\\n指紋：%1\\n\\n"
        "同樣可能是中間人。要繼續嗎？",
    "无法校验主机指纹。要继续吗？": "無法驗證主機指紋。要繼續嗎？",
    "主机身份确认": "主機身分確認",

    # ---------- SshWorker ----------
    "未知错误": "未知錯誤", "无法创建 SSH 会话": "無法建立 SSH 工作階段",
    "连接失败：%1": "連線失敗：%1", "主机指纹校验出错：%1": "主機指紋驗證錯誤：%1",
    "无法读取服务器公钥：%1": "無法讀取伺服器公開金鑰：%1",
    "用户拒绝了服务器指纹": "使用者拒絕了伺服器指紋", "认证失败：%1": "認證失敗：%1",
    "打开会话通道失败：%1": "開啟工作階段通道失敗：%1", "申请 pty 失败：%1": "要求 pty 失敗：%1",
    "启动 shell 失败：%1": "啟動 shell 失敗：%1",
    "无法创建 SFTP 通道：%1": "無法建立 SFTP 通道：%1",
    "SFTP 初始化失败：%1": "SFTP 初始化失敗：%1", "已取消": "已取消",
    "新建目录 %1 失败：%2": "新增目錄 %1 失敗：%2", "新建文件 %1 失败：%2": "新增檔案 %1 失敗：%2",
    "重命名 %1 失败：%2": "重新命名 %1 失敗：%2", "删除 %1 失败：%2": "刪除 %1 失敗：%2",
    "删除目录 %1 失败：%2": "刪除目錄 %1 失敗：%2", "失败": "失敗",
    "打不开目录 %1：%2": "無法開啟目錄 %1：%2", "建不了本地目录 %1": "無法建立本機目錄 %1",
    "建不了远端目录 %1：%2": "無法建立遠端目錄 %1：%2",
    "打不开本地文件 %1：%2": "無法開啟本機檔案 %1：%2",
    "打不开远端文件 %1：%2": "無法開啟遠端檔案 %1：%2",
    "写不了本地文件 %1：%2": "無法寫入本機檔案 %1：%2",
    "读本地文件失败：%1": "讀取本機檔案失敗：%1", "写远端文件失败：%1": "寫入遠端檔案失敗：%1",
    "读远端文件失败：%1": "讀取遠端檔案失敗：%1", "写本地文件失败：%1": "寫入本機檔案失敗：%1",
    "已中断": "已中斷",

    # ---------- TerminalSessionBase ----------
    "会话已结束": "工作階段已結束", "重连": "重新連線", "关闭": "關閉",
    "复制\\t%1": "複製\\t%1", "粘贴\\t%1": "貼上\\t%1", "保存到知识库": "儲存到知識庫",
}
