"""第十八批：端口转发规则持久化（P1-1）。

EN 逐条手写；TW 只写要在 opencc s2twp 底稿之上覆盖的台湾用语
（端口→連接埠、转发→轉送、添加→新增、保存→儲存、伺服器 等）。
"""

EN = {
    # ---------- ConnectionDialog ----------
    "端口转发规则": "Port forwarding rules",
    "没有保存规则": "No saved rules",
    "编辑规则…": "Edit rules…",
    "连上这条连接时自动启动；本地监听绑定 127.0.0.1。":
        "Starts automatically when this connection opens; local listeners bind 127.0.0.1.",
    "%1 条规则：%2": "%1 rule(s): %2",

    # ---------- SshSession ----------
    "%1：%2": "%1: %2",
    "端口转发没有全部启动：\n%1": "Some port forwards did not start:\n%1",

    # ---------- SshTunnelManager ----------
    "本机目标主机、本机目标端口都要填":
        "Both the local target host and local target port are required",
    "规则不完整": "The rule is incomplete",

    # ---------- SshWorker ----------
    "服务端没有返回实际监听端口，请给这条规则填一个固定的远端端口。":
        "The server did not report the actual listen port; give this rule a fixed remote port.",

    # ---------- TunnelDialog ----------
    "这里新增的规则只对当前这条 SSH 连接有效，关掉标签页就失效；"
    "要每次连上都自动启动，请到连接设置的「端口转发规则」里保存。"
    "本地监听都绑定在 127.0.0.1，不会暴露到局域网。":
        "Rules added here only apply to this SSH session and stop when the tab closes. "
        "To start them automatically on every connection, save them under Port forwarding rules "
        "in the connection settings. Local listeners bind 127.0.0.1 and are not exposed to the LAN.",

    # ---------- TunnelRule（core）----------
    "本地 %1 → %2": "Local %1 → %2",
    "SOCKS5 %1": "SOCKS5 %1",
    "远程 %1 → 本机 %2": "Remote %1 → local %2",

    # ---------- TunnelRulesDialog ----------
    "本地": "Local",
    "远程": "Remote",
    "SOCKS5": "SOCKS5",
    "这些规则保存在连接里，每次连上自动启动。本地监听都绑定 127.0.0.1，"
    "不会暴露到局域网；临时规则请在会话里的「隧道」弹窗里加。":
        "These rules are saved with the connection and start automatically on every connect. "
        "Local listeners bind 127.0.0.1 and are not exposed to the LAN; add one-off rules in the "
        "session's Tunnels dialog.",
    "本地转发": "Local forwarding",
    "动态代理 (SOCKS5)": "Dynamic proxy (SOCKS5)",
    "远程转发": "Remote forwarding",
    "远端监听地址": "Remote bind address",
    "留空由服务端决定": "Leave blank to let the server decide",
    "本地端口": "Local port",
    "目标主机": "Target host",
    "类型": "Type",
    "目标端口": "Target port",
    "添加": "Add",
    "监听": "Listen",
    "目标": "Target",
    "删除选中": "Remove selected",
    "取消": "Cancel",
    "保存": "Save",
    "远端端口": "Remote port",
    "本机目标主机": "Local target host",
    "留空由服务端挑选": "Leave blank to let the server choose",
    "监听端口要填 1-65535": "The listen port must be 1-65535",
    "远端端口要么留空，要么填 1-65535": "The remote port must be blank or 1-65535",
    "目标主机和目标端口都要填": "Both the target host and target port are required",
    "已经有一条规则在监听 %1 端口 %2": "A %1 rule is already listening on port %2",
}

TW = {
    "端口转发规则": "連接埠轉送規則",
    "没有保存规则": "沒有儲存的規則",
    "编辑规则…": "編輯規則…",
    "连上这条连接时自动启动；本地监听绑定 127.0.0.1。":
        "連上這條連線時自動啟動；本機監聽綁定 127.0.0.1。",
    "%1 条规则：%2": "%1 條規則：%2",
    "端口转发没有全部启动：\n%1": "連接埠轉送沒有全部啟動：\n%1",
    "本机目标主机、本机目标端口都要填": "本機目標主機、本機目標連接埠都要填",
    "规则不完整": "規則不完整",
    "服务端没有返回实际监听端口，请给这条规则填一个固定的远端端口。":
        "伺服器沒有傳回實際監聽連接埠，請給這條規則填一個固定的遠端連接埠。",
    "这里新增的规则只对当前这条 SSH 连接有效，关掉标签页就失效；"
    "要每次连上都自动启动，请到连接设置的「端口转发规则」里保存。"
    "本地监听都绑定在 127.0.0.1，不会暴露到局域网。":
        "這裡新增的規則只對目前這條 SSH 連線有效，關掉分頁就失效；"
        "要每次連上都自動啟動，請到連線設定的「連接埠轉送規則」裡儲存。"
        "本機監聽都綁定在 127.0.0.1，不會暴露到區域網路。",
    "本地 %1 → %2": "本機 %1 → %2",
    "远程 %1 → 本机 %2": "遠端 %1 → 本機 %2",
    "本地": "本機",
    "远程": "遠端",
    "这些规则保存在连接里，每次连上自动启动。本地监听都绑定 127.0.0.1，"
    "不会暴露到局域网；临时规则请在会话里的「隧道」弹窗里加。":
        "這些規則儲存在連線裡，每次連上自動啟動。本機監聽都綁定 127.0.0.1，"
        "不會暴露到區域網路；臨時規則請在工作階段的「通道」彈窗裡加。",
    "本地转发": "本機轉送",
    "动态代理 (SOCKS5)": "動態代理 (SOCKS5)",
    "远程转发": "遠端轉送",
    "远端监听地址": "遠端監聽位址",
    "留空由服务端决定": "留空由伺服器決定",
    "本地端口": "本機連接埠",
    "目标主机": "目標主機",
    "类型": "類型",
    "目标端口": "目標連接埠",
    "添加": "新增",
    "监听": "監聽",
    "目标": "目標",
    "删除选中": "刪除選取",
    "保存": "儲存",
    "远端端口": "遠端連接埠",
    "本机目标主机": "本機目標主機",
    "留空由服务端挑选": "留空由伺服器挑選",
    "监听端口要填 1-65535": "監聽連接埠要填 1-65535",
    "远端端口要么留空，要么填 1-65535": "遠端連接埠要嘛留空，要嘛填 1-65535",
    "目标主机和目标端口都要填": "目標主機和目標連接埠都要填",
    "已经有一条规则在监听 %1 端口 %2": "已經有一條規則在監聽 %1 連接埠 %2",
}
