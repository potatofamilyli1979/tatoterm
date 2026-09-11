"""第十一批：core 收尾（连接状态标签、同步冲突条目里的分类标签）。

EN 逐条手写；TW 只写要在 opencc s2twp 底稿之上覆盖的台湾用语。
translator.cpp 里的语言自称（简体中文/繁體中文）与日志串按设计**不翻译**，
所以这里没有它们的词条。
"""

EN = {
    # ---------- ConnectionState ----------
    "连接中": "Connecting",
    "重连中": "Reconnecting",
    "已关闭": "Closed",

    # ---------- SyncClient ----------
    # 冲突列表里每条的分类标签，用单数（导航里那个「连接」= Connections 是复数）
    ("SyncClient", "连接"): "Connection",
    "知识库文档": "Knowledge base document",
    "%1 字": "%1 characters",
    "云端已更新": "Updated in the cloud",
    "%1 人": "%1 members",
}

TW = {
    # ---------- ConnectionState ----------
    "连接中": "連線中", "重连中": "重新連線中", "已关闭": "已關閉",

    # ---------- SyncClient ----------
    "知识库文档": "知識庫文件", "%1 字": "%1 字",
    "云端已更新": "雲端已更新", "%1 人": "%1 人",
}
