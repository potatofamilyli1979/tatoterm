"""本批新增字符串的译文词典（纯数据，由 tools/i18n/fill_all.py 读取）。

EN 是逐条手写的英文；TW 是在 opencc s2twp 底稿之上、按台湾软件用语
人工覆盖的那部分（opencc 只做简繁字形转换，不管地区用词）。
新增一批时：复制本文件改内容，或直接新建一个 NN-xxx.py 放到同目录即可，
fill_all.py 会自动按文件名顺序合并。
"""

EN = {
    '“%1”当前仍处于活动状态，关闭这个 tab 会断开连接。确定要关闭吗？':
        '"%1" is still active; closing this tab disconnects it. Close anyway?',
    '下划线':
        'Underline',
    '保存文档':
        'Save document',
    '关闭当前 tab':
        'Close current tab',
    '关闭连接':
        'Close connection',
    '切到上一个 tab':
        'Previous tab',
    '切到下一个 tab':
        'Next tab',
    '切换全屏':
        'Toggle fullscreen',
    '发送 Ctrl+Alt+Del':
        'Send Ctrl+Alt+Del',
    '取消':
        'Cancel',
    '向下还原':
        'Restore down',
    '命令面板 / 快速连接':
        'Command palette / Quick connect',
    '回到连接 tab':
        'Go to connection tab',
    '复制':
        'Copy',
    '已抓取 · Ctrl+Alt+Enter 释放':
        'Grabbed · Ctrl+Alt+Enter releases',
    '已抓取 · Ctrl+Alt+Enter 释放 · Ctrl+Alt+End 发送 Ctrl+Alt+Del':
        'Grabbed · Ctrl+Alt+Enter releases · Ctrl+Alt+End sends Ctrl+Alt+Del',
    '已退出':
        'Disconnected',
    '斜体':
        'Italic',
    '新建本地终端':
        'New local terminal',
    '最大化':
        'Maximize',
    '知识库':
        'Knowledge base',
    '窗口':
        'Window',
    '粗体':
        'Bold',
    '粘贴':
        'Paste',
    '终端':
        'Terminal',
    '跳到最后一个 tab':
        'Go to last tab',
    '远程文件':
        'Remote files',
    '远程文件管理 (Ctrl+⇧+B)':
        'Remote file manager (Ctrl+⇧+B)',
    '远程文件管理面板':
        'Remote file manager panel',
    '远程桌面':
        'Remote desktop',
    '释放 / 抓取键鼠':
        'Release / grab keyboard and mouse',
}

TW = {
    '“%1”当前仍处于活动状态，关闭这个 tab 会断开连接。确定要关闭吗？':
        '「%1」目前仍在作用中，關閉這個頁籤會中斷連線。確定要關閉嗎？',
    '下划线':
        '底線',
    '保存文档':
        '儲存文件',
    '关闭当前 tab':
        '關閉目前頁籤',
    '关闭连接':
        '關閉連線',
    '切到上一个 tab':
        '切換到上一個頁籤',
    '切到下一个 tab':
        '切換到下一個頁籤',
    '切换全屏':
        '切換全螢幕',
    '发送 Ctrl+Alt+Del':
        '傳送 Ctrl+Alt+Del',
    '取消':
        '取消',
    '向下还原':
        '向下還原',
    '命令面板 / 快速连接':
        '命令面板 / 快速連線',
    '回到连接 tab':
        '回到連線頁籤',
    '复制':
        '複製',
    '已抓取 · Ctrl+Alt+Enter 释放':
        '已抓取 · Ctrl+Alt+Enter 釋放',
    '已抓取 · Ctrl+Alt+Enter 释放 · Ctrl+Alt+End 发送 Ctrl+Alt+Del':
        '已抓取 · Ctrl+Alt+Enter 釋放 · Ctrl+Alt+End 傳送 Ctrl+Alt+Del',
    '已退出':
        '已結束',
    '斜体':
        '斜體',
    '新建本地终端':
        '新增本機終端機',
    '最大化':
        '最大化',
    '知识库':
        '知識庫',
    '窗口':
        '視窗',
    '粗体':
        '粗體',
    '粘贴':
        '貼上',
    '终端':
        '終端機',
    '跳到最后一个 tab':
        '跳到最後一個頁籤',
    '远程文件':
        '遠端檔案',
    '远程文件管理 (Ctrl+⇧+B)':
        '遠端檔案管理 (Ctrl+⇧+B)',
    '远程文件管理面板':
        '遠端檔案管理面板',
    '远程桌面':
        '遠端桌面',
    '释放 / 抓取键鼠':
        '釋放 / 抓取鍵盤滑鼠',
}
