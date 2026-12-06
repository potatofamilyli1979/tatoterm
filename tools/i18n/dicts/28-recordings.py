"""第二十八批：会话录制与审计导出（P2-2）。

EN 逐条手写；TW 用台湾用语（錄製、會話、匯出、稽核、終端、檔案）。
"""

EN = {
    "%1失败：%2%3": "%1 failed: %2%3",
    "创建导出目录": "Create export directory",
    "复制录制文件": "Copy recording file",
    "读取录制文件": "Read recording file",
    "录制文件 header 损坏：%1": "Recording header is corrupted: %1",
    "写入审计文件": "Write audit file",
    "提交审计文件": "Commit audit file",
    "删除录制文件失败：%1": "Failed to delete recording: %1",
    "会话录制": "Session recordings",
    "开始时间": "Started",
    "会话": "Session",
    "用户": "User",
    "目标": "Target",
    "时长": "Duration",
    "大小": "Size",
    "状态": "Status",
    "刷新": "Refresh",
    "导出录制…": "Export recording…",
    "导出审计 JSON…": "Export audit JSON…",
    "打开目录": "Open folder",
    "删除": "Delete",
    "关闭": "Close",
    "已完成": "Finished",
    "未完成/异常退出": "Unfinished/crashed",
    "读取录制目录失败：%1": "Failed to read recording directory: %1",
    "还没有录制。打开一个终端，点状态栏的「录制」开始。文件目录：%1":
        "No recordings yet. Open a terminal and click \"Record\" in the status bar. Folder: %1",
    "共 %1 条录制。录制只保存终端输出，不保存按键；密码输入不会回显。目录：%2":
        "%1 recording(s). Recordings store terminal output only, not keystrokes; password input is not "
        "echoed. Folder: %2",
    "导出到目录": "Export to folder",
    "导出失败": "Export failed",
    "已导出": "Exported",
    "录制文件已复制到：%1": "Recording copied to: %1",
    "导出审计 JSON": "Export audit JSON",
    "JSON 文件 (*.json)": "JSON files (*.json)",
    "审计 JSON：%1": "Audit JSON: %1",
    "删除录制": "Delete recording",
    "删除这条录制及其 metadata？此操作不可撤销。":
        "Delete this recording and its metadata? This cannot be undone.",
    "删除失败": "Delete failed",
    "创建录制目录失败：%1": "Failed to create recording directory: %1",
    "无法创建录制文件：%1（%2）": "Cannot create recording file: %1 (%2)",
    "录制": "Record",
    "录制终端输出（asciinema .cast）": "Record terminal output (asciinema .cast)",
    "● 录制中": "● Recording",
    "正在录制终端输出，点击停止并保存": "Recording terminal output; click to stop and save",
    "会话录制…": "Session recordings…",
    "查看、导出或删除本机会话录制": "View, export, or delete local session recordings",
    "开始录制会话": "Start recording session",
    "录制会保存终端输出（包括命令回显），可能包含敏感信息。\n"
    "密码输入不会回显，但屏幕上出现的其他密钥/令牌会被录下来。\n\n"
    "文件存在本机，权限 0600。继续吗？":
        "Recording saves terminal output (including command echo), which may contain sensitive "
        "information. Password input is not echoed, but other keys/tokens visible on screen will be "
        "recorded.\n\nThe file stays local with mode 0600. Continue?",
    "录制失败": "Recording failed",
    "录制已保存": "Recording saved",
    "文件：%1\n\n这是 asciinema 兼容的 .cast 文件，可在录制列表里导出审计 JSON。":
        "File: %1\n\nThis is an asciinema-compatible .cast file; export audit JSON from the recording "
        "list if needed.",
}

TW = {
    "%1失败：%2%3": "%1失敗：%2%3",
    "创建导出目录": "建立匯出目錄",
    "复制录制文件": "複製錄製檔案",
    "读取录制文件": "讀取錄製檔案",
    "录制文件 header 损坏：%1": "錄製檔案 header 損壞：%1",
    "写入审计文件": "寫入稽核檔案",
    "提交审计文件": "提交稽核檔案",
    "删除录制文件失败：%1": "刪除錄製檔案失敗：%1",
    "会话录制": "會話錄製",
    "开始时间": "開始時間",
    "会话": "會話",
    "用户": "使用者",
    "目标": "目標",
    "时长": "時長",
    "大小": "大小",
    "状态": "狀態",
    "刷新": "重新整理",
    "导出录制…": "匯出錄製…",
    "导出审计 JSON…": "匯出稽核 JSON…",
    "打开目录": "開啟目錄",
    "删除": "刪除",
    "关闭": "關閉",
    "已完成": "已完成",
    "未完成/异常退出": "未完成/異常結束",
    "读取录制目录失败：%1": "讀取錄製目錄失敗：%1",
    "还没有录制。打开一个终端，点状态栏的「录制」开始。文件目录：%1":
        "還沒有錄製。開啟一個終端機，點狀態列的「錄製」開始。檔案目錄：%1",
    "共 %1 条录制。录制只保存终端输出，不保存按键；密码输入不会回显。目录：%2":
        "共 %1 條錄製。錄製只儲存終端輸出，不儲存按鍵；密碼輸入不會回顯。目錄：%2",
    "导出到目录": "匯出到目錄",
    "导出失败": "匯出失敗",
    "已导出": "已匯出",
    "录制文件已复制到：%1": "錄製檔案已複製到：%1",
    "导出审计 JSON": "匯出稽核 JSON",
    "JSON 文件 (*.json)": "JSON 檔案 (*.json)",
    "审计 JSON：%1": "稽核 JSON：%1",
    "删除录制": "刪除錄製",
    "删除这条录制及其 metadata？此操作不可撤销。":
        "刪除這條錄製及其 metadata？此操作無法復原。",
    "删除失败": "刪除失敗",
    "创建录制目录失败：%1": "建立錄製目錄失敗：%1",
    "无法创建录制文件：%1（%2）": "無法建立錄製檔案：%1（%2）",
    "录制": "錄製",
    "录制终端输出（asciinema .cast）": "錄製終端輸出（asciinema .cast）",
    "● 录制中": "● 錄製中",
    "正在录制终端输出，点击停止并保存": "正在錄製終端輸出，點擊停止並儲存",
    "会话录制…": "會話錄製…",
    "查看、导出或删除本机会话录制": "檢視、匯出或刪除本機會話錄製",
    "开始录制会话": "開始錄製會話",
    "录制会保存终端输出（包括命令回显），可能包含敏感信息。\n"
    "密码输入不会回显，但屏幕上出现的其他密钥/令牌会被录下来。\n\n"
    "文件存在本机，权限 0600。继续吗？":
        "錄製會儲存終端輸出（包括指令回顯），可能包含敏感資訊。"
        "密碼輸入不會回顯，但畫面上出現的其他金鑰/權杖會被錄下來。\n\n"
        "檔案存在本機，權限 0600。繼續嗎？",
    "录制失败": "錄製失敗",
    "录制已保存": "錄製已儲存",
    "文件：%1\n\n这是 asciinema 兼容的 .cast 文件，可在录制列表里导出审计 JSON。":
        "檔案：%1\n\n這是 asciinema 相容的 .cast 檔案，可在錄製清單裡匯出稽核 JSON。",
}
