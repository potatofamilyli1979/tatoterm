"""第六批：知识库（分类侧栏、列表、编辑器工具栏、共享对话框、共享文档浏览）。

EN 逐条手写；TW 只写要在 opencc s2twp 底稿之上覆盖的台湾用语
（共享→分享、文档→文件、代码→程式碼、加载→載入、列/欄 等）。
"""

EN = {
    # ---------- KbCategoryPanel ----------
    "全文搜索": "Full-text search",
    "全部": "All",
    "全部文档": "All documents",
    "最近编辑": "Recently edited",
    "待同步": "Pending sync",
    "团队共享": "Shared with team",
    "公开共享": "Public sharing",
    "共享给我": "Shared with me",
    "团队的": "From teams",
    "公开的": "Public",
    "分类": "Categories",
    "标签": "Tags",

    # ---------- KbDocItemDelegate ----------
    "从未": "Never",
    "昨天": "Yesterday",
    "%1 天前": "%1 days ago",
    "团队": "Team",
    "公开": "Public",

    # ---------- KbDocListPanel ----------
    "新建文档": "New document",
    "按修改时间": "By modified time",
    "%1 篇 · 按修改时间": "%1 documents · by modified time",
    "按标题": "By title",
    "%1 篇 · 按标题": "%1 documents · by title",

    # ---------- KbEditorView ----------
    "未命名文档": "Untitled document",
    ("KbEditorView", "共享"): "Share",
    ("ShareDialog", "共享"): "Share",
    "保存": "Save",
    "普通": "Normal",
    "源码": "Source",
    "粗体": "Bold",
    "斜体": "Italic",
    "下划线": "Underline",
    "标题 %1": "Heading %1",
    "正文": "Body text",
    "引用": "Blockquote",
    "有序列表": "Numbered list",
    "无序列表": "Bulleted list",
    "段落": "Paragraph",
    "插入": "Insert",
    "图片": "Image",
    "分割线": "Horizontal rule",
    "表格": "Table",
    "代码块": "Code block",
    "上方新段落": "New paragraph above",
    "下方新段落": "New paragraph below",
    "删除线": "Strikethrough",
    "行内代码": "Inline code",
    "链接": "Link",
    "清除格式": "Clear formatting",
    "提升标题级别": "Promote heading",
    "降低标题级别": "Demote heading",
    "代码块语言": "Code block language",
    "语言(可留空，用于语法高亮，如 python/javascript)：":
        "Language (can be left empty; used for syntax highlighting, e.g. python/javascript):",
    "插入表格": "Insert table",
    "列数：": "Columns:",
    "行数：": "Rows:",
    "插入链接": "Insert link",
    "链接地址：": "Link address:",
    "插入图片": "Insert image",
    "图片文件 (*.png *.jpg *.jpeg *.gif *.bmp *.webp)":
        "Image files (*.png *.jpg *.jpeg *.gif *.bmp *.webp)",
    "未保存": "Unsaved",
    "已保存": "Saved",
    "本地 · 待同步": "Local · pending sync",
    "行 %1 列 %2": "Line %1, column %2",
    "    Ctrl+S 保存": "    Ctrl+S to save",
    "＋ 标签": "＋ Tag",
    "添加标签": "Add tag",
    "标签名：": "Tag name:",

    # ---------- ShareDialog ----------
    "共享范围": "Sharing scope",
    "仅自己": "Only me",
    "只在本人各设备之间同步": "Sync only between my own devices",
    "团队成员可见，可选是否允许编辑": "Visible to team members; editing can be allowed",
    "%1 · %2 人": "%1 · %2 people",
    "所有人可见，只读": "Visible to everyone, read-only",
    "共享前请确认正文不含主机地址、口令或客户信息——公开共享无法撤回已被他人保存的副本。":
        "Before sharing, check that the text contains no host addresses, passphrases or customer "
        "information — with public sharing you cannot recall copies that others have already saved.",
    "取消": "Cancel",
    "当前：仅自己": "Current: only me",
    "当前：团队共享": "Current: shared with team",
    "当前：公开共享": "Current: public sharing",
    "共享到团队": "Share with team",
    "公开分享": "Make public",
    "取消共享": "Stop sharing",

    # ---------- SharedKbView ----------
    "搜索共享文档": "Search shared documents",
    "上一页": "Previous page",
    "下一页": "Next page",
    "保存到个人知识库": "Save to my knowledge base",
    "正在加载…": "Loading…",
    "%1 · 团队共享（%2）": "%1 · shared with team (%2)",
    "%1 · 公开共享": "%1 · public sharing",
    "还没有人向你共享文档。": "Nobody has shared a document with you yet.",
    "没有匹配的文档。": "No matching documents.",
    "第 %1 页 · 共 %2 篇": "Page %1 · %2 documents in total",
    "团队共享（%1）": "Shared with team (%1)",
    "正在保存…": "Saving…",
    "已保存到个人知识库：%1": "Saved to my knowledge base: %1",
}

TW = {
    # ---------- KbCategoryPanel ----------
    "全文搜索": "全文搜尋", "全部文档": "全部文件", "最近编辑": "最近編輯",
    "团队共享": "團隊分享", "公开共享": "公開分享", "共享给我": "分享給我",
    "分类": "分類", "标签": "標籤",

    # ---------- KbDocItemDelegate ----------
    "%1 天前": "%1 天前",

    # ---------- KbDocListPanel ----------
    "新建文档": "新增文件", "按修改时间": "依修改時間", "按标题": "依標題",
    "%1 篇 · 按修改时间": "%1 篇 · 依修改時間", "%1 篇 · 按标题": "%1 篇 · 依標題",

    # ---------- KbEditorView ----------
    "未命名文档": "未命名文件", "普通": "一般", "源码": "原始碼",
    "标题 %1": "標題 %1", "正文": "內文", "有序列表": "有序清單",
    "无序列表": "無序清單", "分割线": "分隔線", "代码块": "程式碼區塊",
    "删除线": "刪除線", "行内代码": "行內程式碼", "链接": "連結",
    "提升标题级别": "提升標題層級", "降低标题级别": "降低標題層級",
    "代码块语言": "程式碼區塊語言",
    "语言(可留空，用于语法高亮，如 python/javascript)：":
        "語言（可留空，用於語法醒目提示，如 python/javascript）：",
    "列数：": "欄數：", "行数：": "列數：", "链接地址：": "連結位址：",
    "图片文件 (*.png *.jpg *.jpeg *.gif *.bmp *.webp)":
        "圖片檔案 (*.png *.jpg *.jpeg *.gif *.bmp *.webp)",
    "未保存": "未儲存", "已保存": "已儲存", "本地 · 待同步": "本機 · 待同步",
    "行 %1 列 %2": "第 %1 行 第 %2 欄", "    Ctrl+S 保存": "    Ctrl+S 儲存",
    "＋ 标签": "＋ 標籤", "添加标签": "新增標籤", "标签名：": "標籤名稱：",

    # ---------- ShareDialog ----------
    "共享范围": "分享範圍", "仅自己": "僅限自己",
    "只在本人各设备之间同步": "只在本人各裝置之間同步",
    "团队成员可见，可选是否允许编辑": "團隊成員可見，可選擇是否允許編輯",
    "公开共享": "公開分享", "所有人可见，只读": "所有人可見，唯讀",
    "共享前请确认正文不含主机地址、口令或客户信息——公开共享无法撤回已被他人保存的副本。":
        "分享前請確認內文不含主機位址、密語或客戶資訊——公開分享無法撤回已被他人儲存的副本。",
    "当前：仅自己": "目前：僅限自己", "当前：团队共享": "目前：團隊分享",
    "当前：公开共享": "目前：公開分享", "共享到团队": "分享到團隊",
    "公开分享": "公開分享", "取消共享": "取消分享",

    # ---------- SharedKbView ----------
    "搜索共享文档": "搜尋分享文件", "上一页": "上一頁", "下一页": "下一頁",
    "保存到个人知识库": "儲存到個人知識庫", "正在加载…": "載入中…",
    "%1 · 团队共享（%2）": "%1 · 團隊分享（%2）", "%1 · 公开共享": "%1 · 公開分享",
    "还没有人向你共享文档。": "還沒有人分享文件給你。",
    "没有匹配的文档。": "沒有符合的文件。",
    "团队共享（%1）": "團隊分享（%1）", "正在保存…": "儲存中…",
    "已保存到个人知识库：%1": "已儲存到個人知識庫：%1",
}
