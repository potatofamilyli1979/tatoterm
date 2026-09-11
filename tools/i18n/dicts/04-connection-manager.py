"""第四批：连接管理器（连接对话框/主机列表/详情面板/分组面板/侧栏/快速连接）。

EN 逐条手写；TW 只写要在 opencc s2twp 底稿之上覆盖的台湾用语
（opencc 只做简繁字形转换，不管地区用词）。
"""

EN = {
    # ConnectionDialog —— 连接对话框
    "本地": "Local",
    "新建连接": "New connection",
    "名称": "Name",
    "主机": "Host",
    "端口": "Port",
    "用户名": "Username",
    "私钥文件": "Private key file",
    "密码": "Password",
    "认证方式": "Authentication",
    "私钥": "Private key",
    "浏览": "Browse…",
    "保存到系统密钥链（libsecret / Credential Manager）":
        "Save to the system keychain (libsecret / Credential Manager)",
    "系统未安装 sshpass，保存的密码不会自动填入，仍需手动在终端里输入":
        "sshpass is not installed, so the saved password is not filled in automatically; "
        "you still have to type it in the terminal",
    "跳板机": "Jump host",
    "分组（可直接输入新名字）": "Group (you can type a new name)",
    "空格分隔，例如 k8s gpu idc-bj": "Space separated, e.g. k8s gpu idc-bj",
    "标签": "Tags",
    "登录后执行": "Run after login",
    "收藏": "Favorite",
    "取消": "Cancel",
    "保存": "Save",
    "保存并连接": "Save and connect",
    "不经跳板机": "No jump host",
    "选择私钥文件": "Choose private key file",
    "编辑连接": "Edit connection",
    "请填写名称。": "Please enter a name.",
    "请填写主机地址。": "Please enter a host address.",
    "保存失败：%1": "Saving failed: %1",

    # 同源词在不同上下文含义不同时，用 (上下文, 源文) 形式的键
    ("ConnectionManagerView", "团队"): "Teams",
    ("DetailPanel", "连接"): "Connect",
    ("DetailPanel", "未保存"): "Not saved",
    ("HostListView", "分组"): "Group",

    # ConnectionManagerView —— 左侧工具栏
    "连接": "Connections",
    "知识库": "Knowledge base",
    "团队": "Teams",
    "消息": "Messages",
    "升级": "Upgrade",
    "设置": "Settings",
    "账号与同步 · %1": "Account and sync · %1",
    "账号与同步(未登录)": "Account and sync (signed out)",

    # DetailPanel —— 右侧详情面板
    "选中左侧一台主机查看详情": "Select a host on the left to see its details",
    "本地终端": "Local terminal",
    "切到该 tab": "Switch to that tab",
    "再开一个": "Open another",
    "编辑": "Edit",
    "认证": "Authentication",
    "口令": "Passphrase",
    "未保存": "Not saved",
    "密钥链": "Keychain",
    "本次会话": "This session",
    "状态": "Status",
    "已连接": "Connected",

    # GroupPanel —— 分组侧栏
    "筛选分组": "Filter groups",
    "全部": "All",
    "全部主机": "All hosts",
    "最近 7 天": "Last 7 days",
    "分组": "Groups",

    # HostListView —— 主机列表
    "从未": "Never",
    "刚刚": "Just now",
    "%1 分钟": "%1 min",
    "%1 小时": "%1 h",
    "昨天": "Yesterday",
    "%1 天": "%1 d",
    "搜索名称 / 地址 / 标签，或 group:xxx proto:ssh":
        "Search name / address / tag, or group:xxx proto:ssh",
    "+ 新建连接": "+ New connection",
    "最近使用": "Recently used",
    "协议": "Protocol",
    "地址": "Address",
    "双击 / 回车连接": "Double-click / Enter to connect",
    "命中 %1 / %2 台": "%1 of %2 hosts",

    # QuickConnectDialog
    "快速连接": "Quick connect",
    "名称 / 地址 / group:xxx proto:ssh…": "Name / address / group:xxx proto:ssh…",
}

TW = {
    "本地": "本機", "新建连接": "新增連線", "主机": "主機", "端口": "連接埠",
    "用户名": "使用者名稱", "私钥文件": "私鑰檔案", "私钥": "私鑰", "浏览": "瀏覽…",
    "保存到系统密钥链（libsecret / Credential Manager）":
        "儲存到系統鑰匙圈（libsecret / Credential Manager）",
    "系统未安装 sshpass，保存的密码不会自动填入，仍需手动在终端里输入":
        "系統未安裝 sshpass，儲存的密碼不會自動填入，仍需在終端機手動輸入",
    "跳板机": "跳板主機", "分组（可直接输入新名字）": "群組（可直接輸入新名稱）",
    "空格分隔，例如 k8s gpu idc-bj": "以空格分隔，例如 k8s gpu idc-bj",
    "标签": "標籤", "登录后执行": "登入後執行", "收藏": "我的最愛",
    "保存": "儲存", "保存并连接": "儲存並連線", "不经跳板机": "不使用跳板主機",
    "选择私钥文件": "選擇私鑰檔案", "编辑连接": "編輯連線", "请填写名称。": "請填寫名稱。",
    "请填写主机地址。": "請填寫主機位址。", "保存失败：%1": "儲存失敗：%1",
    "连接": "連線", "消息": "訊息", "设置": "設定", "账号与同步 · %1": "帳號與同步 · %1",
    "账号与同步(未登录)": "帳號與同步（未登入）",
    "选中左侧一台主机查看详情": "選取左側一台主機查看詳細資料", "本地终端": "本機終端機",
    "切到该 tab": "切換到該頁籤", "再开一个": "再開一個", "编辑": "編輯",
    "认证方式": "認證方式", "认证": "認證", "口令": "密語", "未保存": "未儲存",
    "密钥链": "鑰匙圈", "本次会话": "本次工作階段", "状态": "狀態", "已连接": "已連線",
    "筛选分组": "篩選群組", "全部主机": "全部主機", "分组": "群組",
    "%1 分钟": "%1 分鐘", "%1 小时": "%1 小時",
    "搜索名称 / 地址 / 标签，或 group:xxx proto:ssh":
        "搜尋名稱 / 位址 / 標籤，或 group:xxx proto:ssh",
    "+ 新建连接": "+ 新增連線", "协议": "通訊協定", "地址": "位址",
    "双击 / 回车连接": "連按兩下 / Enter 連線", "命中 %1 / %2 台": "命中 %1 / %2 台",
    "快速连接": "快速連線",
    "名称 / 地址 / group:xxx proto:ssh…": "名稱 / 位址 / group:xxx proto:ssh…",
}
