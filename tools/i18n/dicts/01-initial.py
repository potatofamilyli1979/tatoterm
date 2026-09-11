"""本批新增字符串的译文词典（纯数据，由 tools/i18n/fill_all.py 读取）。

EN 是逐条手写的英文；TW 是在 opencc s2twp 底稿之上、按台湾软件用语
人工覆盖的那部分（opencc 只做简繁字形转换，不管地区用词）。
新增一批时：复制本文件改内容，或直接新建一个 NN-xxx.py 放到同目录即可，
fill_all.py 会自动按文件名顺序合并。
"""

EN = {
    'Ctrl+⇧+T 建的 tab 用哪种':
        'Which kind of tab Ctrl+⇧+T opens',
    '上次连接':
        'Last connection',
    '与界面字体搭配使用，汉字走这一款；改动后需重启应用':
        'Used together with the interface font: Chinese characters use this one. Restart required',
    '中文字体':
        'Chinese font',
    '主题':
        'Theme',
    '仅本地终端与 SSH，远程桌面不自动重连':
        'Local terminals and SSH only; remote desktop sessions are not reconnected',
    '关闭有活动会话的窗口前确认':
        'Confirm before closing a window with active sessions',
    '关闭窗口时':
        'When closing a window',
    '列出清单逐条勾选，勾掉的转后台保持':
        'Shows the list to tick off; unticked sessions keep running in the background',
    '删除列':
        'Delete column',
    '删除行':
        'Delete row',
    '删除表格':
        'Delete table',
    '后台会话':
        'Background sessions',
    '启动':
        'Startup',
    '启动时恢复上次会话':
        'Restore last session on startup',
    '在上方插入行':
        'Insert row above',
    '在下方插入行':
        'Insert row below',
    '在右侧插入列':
        'Insert column to the right',
    '在左侧插入列':
        'Insert column to the left',
    '已跳过的版本':
        'Skipped version',
    '开机自动启动':
        'Launch at login',
    '当前跳过：%1':
        'Currently skipping: %1',
    '打开连接管理器':
        'Open connection manager',
    '托盘与窗口':
        'Tray and windows',
    '托盘左键单击':
        'Tray left click',
    '改动后需重启应用':
        'Restart required',
    '新建本地终端':
        'New local terminal',
    '更新渠道':
        'Update channel',
    '最小化到托盘':
        'Minimize to tray',
    '有窗口时一律激活置前，此项只管无窗口的情形':
        'Always brings a window to the front when one exists; this only applies when there is none',
    '服务器返回的登录响应不完整':
        "The server's sign-in response was incomplete",
    '未命名文档':
        'Untitled document',
    '本地终端':
        'Local terminal',
    '浅色':
        'Light',
    '测试版':
        'Beta',
    '测试版能提前拿到新功能，也可能不够稳定':
        'Beta gets new features earlier, but may be less stable',
    '深色':
        'Dark',
    '清除':
        'Clear',
    '界面':
        'Interface',
    '界面字体':
        'Interface font',
    '界面语言':
        'Interface language',
    '界面语言改完不会立刻生效，需要重启应用':
        'Interface language changes take effect after a restart',
    '登录后驻留托盘，不打开窗口':
        'Stays in the tray after login, no window opens',
    '登录成功，但保存登录状态到系统密钥链失败：%1':
        'Signed in, but saving the session to the system keychain failed: %1',
    '登录状态已失效，请重新登录':
        'Your session has expired, please sign in again',
    '稳定版':
        'Stable',
    '立即重启应用':
        'Restart now',
    '缩放':
        'Zoom',
    '缩放/界面字体改完不会立刻生效，需要重启应用':
        'Zoom and interface font changes take effect after a restart',
    '表格':
        'Table',
    '语言与更新':
        'Language and updates',
    '请先登录账号':
        'Please sign in first',
    '跟随系统':
        'Follow system',
    '这台设备已在账号管理页被撤销，请重新登录':
        'This device was revoked from the account page, please sign in again',
    '这种格式不支持粘贴':
        'This format does not support pasting',
    '这篇文档已经不可见了（可能已被删除，或你已退出对应团队）':
        'This document is no longer visible (it may have been deleted, or you left the team)',
    '连不上服务器':
        'Cannot reach the server',
    '退出 TatoTerm':
        'Quit TatoTerm',
    '退出程序':
        'Quit the application',
    '默认新建':
        'New tab opens',
}

TW = {
    'Ctrl+⇧+T 建的 tab 用哪种':
        'Ctrl+⇧+T 開啟的分頁要用哪一種',
    '与界面字体搭配使用，汉字走这一款；改动后需重启应用':
        '與介面字型搭配使用，漢字使用這一款；變更後需重新啟動',
    '仅本地终端与 SSH，远程桌面不自动重连':
        '僅本機終端機與 SSH，遠端桌面不自動重新連線',
    '关闭有活动会话的窗口前确认':
        '關閉有使用中連線的視窗前確認',
    '列出清单逐条勾选，勾掉的转后台保持':
        '列出清單逐項勾選，未勾選的留在背景繼續執行',
    '删除列':
        '刪除欄',
    '删除行':
        '刪除列',
    '后台会话':
        '背景工作階段',
    '启动时恢复上次会话':
        '啟動時恢復上次的工作階段',
    '在上方插入行':
        '在上方插入列',
    '在下方插入行':
        '在下方插入列',
    '在右侧插入列':
        '在右側插入欄',
    '在左侧插入列':
        '在左側插入欄',
    '已跳过的版本':
        '已略過的版本',
    '当前跳过：%1':
        '目前略過：%1',
    '打开连接管理器':
        '開啟連線管理員',
    '托盘与窗口':
        '系統匣與視窗',
    '托盘左键单击':
        '系統匣左鍵單擊',
    '改动后需重启应用':
        '變更後需重新啟動',
    '新建本地终端':
        '新增本機終端機',
    '更新渠道':
        '更新頻道',
    '最小化到托盘':
        '最小化到系統匣',
    '有窗口时一律激活置前，此项只管无窗口的情形':
        '有視窗時一律帶到最前，此項只在沒有視窗時生效',
    '服务器返回的登录响应不完整':
        '伺服器回傳的登入回應不完整',
    '未命名文档':
        '未命名文件',
    '本地终端':
        '本機終端機',
    '界面语言改完不会立刻生效，需要重启应用':
        '介面語言變更後不會立即生效，需要重新啟動',
    '登录后驻留托盘，不打开窗口':
        '登入後常駐系統匣，不開啟視窗',
    '登录成功，但保存登录状态到系统密钥链失败：%1':
        '登入成功，但無法將登入狀態儲存到系統金鑰鏈：%1',
    '立即重启应用':
        '立即重新啟動',
    '缩放/界面字体改完不会立刻生效，需要重启应用':
        '縮放／介面字型變更後不會立即生效，需要重新啟動',
    '请先登录账号':
        '請先登入帳號',
    '跟随系统':
        '跟隨系統',
    '这台设备已在账号管理页被撤销，请重新登录':
        '這台裝置已在帳號管理頁被撤銷，請重新登入',
    '这种格式不支持粘贴':
        '這種格式不支援貼上',
    '退出 TatoTerm':
        '結束 TatoTerm',
    '退出程序':
        '結束程式',
    '默认新建':
        '預設新分頁',
}
