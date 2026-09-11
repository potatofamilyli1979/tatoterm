"""本批新增字符串的译文词典（纯数据，由 tools/i18n/fill_all.py 读取）。

EN 是逐条手写的英文；TW 是在 opencc s2twp 底稿之上、按台湾软件用语
人工覆盖的那部分（opencc 只做简繁字形转换，不管地区用词）。
新增一批时：复制本文件改内容，或直接新建一个 NN-xxx.py 放到同目录即可，
fill_all.py 会自动按文件名顺序合并。
"""

EN = {
    '%1 条已知主机':
        '%1 known hosts',
    '1 小时':
        '1 hour',
    '15 分钟':
        '15 minutes',
    'Backspace 清除绑定 · Esc 取消录入':
        'Backspace clears the binding · Esc cancels recording',
    'SPICE 与 VNC 生效；RDP 还没有剪贴板通道':
        'Works for SPICE and VNC; RDP has no clipboard channel yet',
    'SSH agent 转发':
        'SSH agent forwarding',
    'USB 重定向':
        'USB redirection',
    'http://主机:端口':
        'http://host:port',
    '下划线':
        'Underline',
    '不要求':
        'Not required',
    '中键粘贴仅 Linux 默认开启':
        'Middle-click paste is on by default on Linux only',
    '主机':
        'Host',
    '主机指纹':
        'Host fingerprints',
    '仅 NLA':
        'NLA only',
    '仅 RDP':
        'RDP only',
    '仅 TLS':
        'TLS only',
    '仅全屏时':
        'Fullscreen only',
    '仅本机→远端':
        'Local to remote only',
    '仅本机密钥链，永不上传':
        'Local keychain only, never uploaded',
    '仅查看模式':
        'View-only mode',
    '以云端为准':
        'Prefer the server',
    '以本机为准':
        'Prefer this machine',
    '作用域':
        'Scope',
    '保存密码与私钥口令':
        'Save passwords and key passphrases',
    '保持比例':
        'Keep aspect ratio',
    '保持连接，只停画面，省 CPU':
        'Keeps the connection, stops drawing to save CPU',
    '光标':
        'Cursor',
    '全部':
        'All',
    '全部恢复默认':
        'Restore all defaults',
    '关于':
        'About',
    '关闭':
        'Off',
    '内置':
        'Bundled',
    '写入文件失败：%1':
        'Failed to write the file: %1',
    '冲突处理':
        'Conflict handling',
    '凭据':
        'Credentials',
    '切换到第 N 个会话 tab':
        'Switch to session tab N',
    '切走 tab 时暂停渲染':
        'Pause rendering when the tab is not active',
    '删除':
        'Delete',
    '剪贴板':
        'Clipboard',
    '动作':
        'Action',
    '动态分辨率（agent）':
        'Dynamic resolution (agent)',
    '协议':
        'Protocol',
    '压缩':
        'Compression',
    '双向':
        'Both ways',
    '发现新版本 %1':
        'Version %1 is available',
    '只进系统密钥链，永不上传服务器':
        'Stored in the system keychain only, never uploaded',
    '同步内容':
        'What to sync',
    '同步冲突时':
        'When a sync conflict occurs',
    '同步链本身不会暂停，冲突条目会在同步完成后按这里的选择处理':
        'Syncing never pauses; conflicting items are handled with this choice once the sync finishes',
    '回滚行数':
        'Scrollback lines',
    '团队与消息':
        'Teams and messages',
    '团队与消息 · %1 个团队':
        'Teams and messages · %1 teams',
    '固定':
        'Fixed',
    '图形管线':
        'Graphics pipeline',
    '地址格式不对':
        'Invalid address',
    '块状':
        'Block',
    '声音':
        'Sound',
    '复制版本信息':
        'Copy version info',
    '外观':
        'Appearance',
    '字体':
        'Font',
    '字体与字号':
        'Font and size',
    '字体平滑':
        'Font smoothing',
    '安全与密钥链':
        'Security and keychain',
    '安全层':
        'Security layer',
    '审计日志只记录主机指纹变更事件':
        'The audit log only records host fingerprint changes',
    '密码与私钥口令':
        'Passwords and key passphrases',
    '对全部 SSH 连接生效，默认关闭':
        'Applies to all SSH connections, off by default',
    '对新建的会话生效':
        'Applies to new sessions',
    '导出':
        'Export',
    '导出快捷键':
        'Export shortcuts',
    '将删除系统密钥链里保存的 %1 条连接密码/私钥口令，下次连接需要重新输入。此操作不可撤销，确定继续吗？':
        'This deletes %1 saved connection password(s)/key passphrase(s) from the system keychain; you will be asked again on the next connection. This cannot be undone. Continue?',
    '将把全部可自定义的快捷键恢复成默认绑定，此操作不可撤销，确定继续吗？':
        'All customizable shortcuts will be reset to their default bindings. This cannot be undone. Continue?',
    '局域网':
        'LAN',
    '已同步设备':
        'Synced devices',
    '已是最新版本（%1）':
        'Up to date (%1)',
    '广域网':
        'WAN',
    '快捷键':
        'Shortcuts',
    '打开':
        'Open',
    '打开审计日志':
        'Open audit log',
    '指纹':
        'Fingerprint',
    '按键':
        'Shortcut',
    '搜索动作或按键':
        'Search actions or keys',
    '搜索设置':
        'Search settings',
    '改动后会退出当前登录——访问令牌由原服务器签发，对新服务器无效':
        'Changing this signs you out: the access token was issued by the old server and is not valid for the new one',
    '日志':
        'Logs',
    '更换服务器':
        'Change server',
    '更换服务器地址会退出当前登录（%1）。\n本地数据不会删除，重新登录后按新服务器的内容同步。\n\n继续吗？':
        'Changing the server address signs out %1.\nLocal data is not deleted; after signing in again, it syncs with the new server.\n\nContinue?',
    '服务器':
        'Server',
    '服务器地址':
        'Server address',
    '服务器地址要以 http:// 或 https:// 开头。':
        'The server address must start with http:// or https://.',
    '未绑定':
        'Not bound',
    '本地终端与远程运维 · SSH RDP SPICE VNC':
        'Local terminal and remote operations · SSH RDP SPICE VNC',
    '本地音频（本机麦克风送到远端）':
        "Local audio (send this machine's microphone to the remote side)",
    '桌面合成':
        'Desktop composition',
    '检查失败：%1':
        'Check failed: %1',
    '检查更新':
        'Check for updates',
    '正在检查…':
        'Checking…',
    '此按键已绑定到「%1」，未保存。':
        'This key is already bound to "%1"; not saved.',
    '每次询问':
        'Ask every time',
    '没有匹配的设置':
        'No matching settings',
    '没有已保存的凭据。':
        'No saved credentials.',
    '清除全部凭据':
        'Clear all credentials',
    '目录':
        'Directories',
    '知识库':
        'Knowledge base',
    '知识库 · %1 篇':
        'Knowledge base · %1 documents',
    '空闲多久后要求重新解锁':
        'Ask for unlock after this much idle time',
    '窗口':
        'Window',
    '竖线':
        'Bar',
    '管理后台':
        'Admin console',
    '粘贴多行前确认':
        'Confirm before pasting multiple lines',
    '系统凭据管理器':
        'System credential manager',
    '系统密钥链（%1，通过 qtkeychain 接入，具体后端取决于当前系统）':
        'System keychain (%1 via qtkeychain; the backend depends on your system)',
    '终端':
        'Terminal',
    '终端配色':
        'Terminal colors',
    '网络质量':
        'Network quality',
    '自动':
        'Automatic',
    '自动协商':
        'Negotiate automatically',
    '自适应窗口':
        'Fit to window',
    '色深':
        'Color depth',
    '获得焦点即抓取':
        'Grab on focus',
    '行为':
        'Behavior',
    '视觉':
        'Visual',
    '视频编码':
        'Video codec',
    '设置':
        'Settings',
    '询问':
        'Ask',
    '账号与同步':
        'Account and sync',
    '超过 3 行或含换行时提示，防误粘命令':
        'Warns when pasting more than 3 lines or a newline, to avoid running unintended commands',
    '运行时':
        'Runtime',
    '远程桌面':
        'Remote desktop',
    '远程桌面 ':
        'Remote desktop',
    '远程音频（远端声音在本机播放）':
        "Remote audio (play the remote side's sound here)",
    '连接与分组':
        'Connections and groups',
    '连接与分组 · %1 台 · %2 组':
        'Connections and groups · %1 hosts · %2 groups',
    '选中即复制':
        'Copy on select',
    '选择目录…':
        'Choose folder…',
    '选择要共享给远端的目录':
        'Choose a folder to share with the remote side',
    '通用':
        'General',
    '配置':
        'Config',
    '配色方案':
        'Color scheme',
    '释放键固定为 Ctrl+Alt+Enter，不可改':
        'The release shortcut is fixed at Ctrl+Alt+Enter',
    '重置':
        'Reset',
    '铃声':
        'Bell',
    '键鼠抓取':
        'Keyboard and mouse grab',
    '驱动器重定向':
        'Drive redirection',
    '默认缩放':
        'Default scaling',
    '（未选择共享目录）':
        '(No shared folder selected)',
}

TW = {
    '%1 条已知主机':
        '%1 筆已知主機',
    'SPICE 与 VNC 生效；RDP 还没有剪贴板通道':
        'SPICE 與 VNC 適用；RDP 還沒有剪貼簿通道',
    'USB 重定向':
        'USB 重導向',
    '中键粘贴仅 Linux 默认开启':
        '中鍵貼上僅 Linux 預設開啟',
    '主机指纹':
        '主機指紋',
    '仅全屏时':
        '僅全螢幕時',
    '仅本机密钥链，永不上传':
        '僅本機鑰匙圈，永不上傳',
    '仅查看模式':
        '僅檢視模式',
    '以本机为准':
        '以本機為準',
    '作用域':
        '作用範圍',
    '保存密码与私钥口令':
        '儲存密碼與私鑰密語',
    '保持连接，只停画面，省 CPU':
        '保持連線，只停畫面，節省 CPU',
    '光标':
        '游標',
    '全部恢复默认':
        '全部恢復預設',
    '内置':
        '內建',
    '写入文件失败：%1':
        '寫入檔案失敗：%1',
    '凭据':
        '憑證',
    '切换到第 N 个会话 tab':
        '切換到第 N 個工作階段頁籤',
    '切走 tab 时暂停渲染':
        '切換到其他頁籤時暫停畫面',
    '剪贴板':
        '剪貼簿',
    '动作':
        '動作',
    '动态分辨率（agent）':
        '動態解析度（agent）',
    '协议':
        '通訊協定',
    '同步链本身不会暂停，冲突条目会在同步完成后按这里的选择处理':
        '同步程序本身不會暫停，衝突項目會在同步完成後依這裡的選擇處理',
    '回滚行数':
        '回捲行數',
    '团队与消息':
        '團隊與訊息',
    '团队与消息 · %1 个团队':
        '團隊與訊息 · %1 個團隊',
    '固定':
        '固定',
    '图形管线':
        '圖形管線',
    '地址格式不对':
        '位址格式不對',
    '块状':
        '方塊',
    '声音':
        '音效',
    '复制版本信息':
        '複製版本資訊',
    '字体':
        '字型',
    '字体与字号':
        '字型與字號',
    '字体平滑':
        '字型平滑',
    '审计日志只记录主机指纹变更事件':
        '稽核日誌只記錄主機指紋變更事件',
    '密码与私钥口令':
        '密碼與私鑰密語',
    '对全部 SSH 连接生效，默认关闭':
        '對全部 SSH 連線生效，預設關閉',
    '对新建的会话生效':
        '對新增的工作階段生效',
    '导出':
        '匯出',
    '导出快捷键':
        '匯出快速鍵',
    '将删除系统密钥链里保存的 %1 条连接密码/私钥口令，下次连接需要重新输入。此操作不可撤销，确定继续吗？':
        '將刪除系統鑰匙圈裡儲存的 %1 筆連線密碼／私鑰密語，下次連線需要重新輸入。此操作無法復原，確定要繼續嗎？',
    '将把全部可自定义的快捷键恢复成默认绑定，此操作不可撤销，确定继续吗？':
        '將把全部可自訂的快速鍵恢復成預設綁定，此操作無法復原，確定要繼續嗎？',
    '局域网':
        '區域網路',
    '已同步设备':
        '已同步裝置',
    '广域网':
        '廣域網路',
    '快捷键':
        '快速鍵',
    '打开':
        '開啟',
    '打开审计日志':
        '開啟稽核日誌',
    '搜索动作或按键':
        '搜尋動作或按鍵',
    '搜索设置':
        '搜尋設定',
    '改动后会退出当前登录——访问令牌由原服务器签发，对新服务器无效':
        '變更後會登出目前的登入——存取權杖由原伺服器簽發，對新伺服器無效',
    '更换服务器':
        '更換伺服器',
    '更换服务器地址会退出当前登录（%1）。\n本地数据不会删除，重新登录后按新服务器的内容同步。\n\n继续吗？':
        '更換伺服器位址會登出目前的登入（%1）。\n本機資料不會刪除，重新登入後會依新伺服器的內容同步。\n\n要繼續嗎？',
    '服务器':
        '伺服器',
    '服务器地址':
        '伺服器位址',
    '服务器地址要以 http:// 或 https:// 开头。':
        '伺服器位址必須以 http:// 或 https:// 開頭。',
    '未绑定':
        '未綁定',
    '本地终端与远程运维 · SSH RDP SPICE VNC':
        '本機終端機與遠端維運 · SSH RDP SPICE VNC',
    '本地音频（本机麦克风送到远端）':
        '本機音訊（本機麥克風送到遠端）',
    '此按键已绑定到「%1」，未保存。':
        '此按鍵已綁定到「%1」，尚未儲存。',
    '没有已保存的凭据。':
        '沒有已儲存的憑證。',
    '清除全部凭据':
        '清除全部憑證',
    '空闲多久后要求重新解锁':
        '閒置多久後要求重新解鎖',
    '竖线':
        '直線',
    '粘贴多行前确认':
        '貼上多行前確認',
    '系统凭据管理器':
        '系統憑證管理員',
    '系统密钥链（%1，通过 qtkeychain 接入，具体后端取决于当前系统）':
        '系統鑰匙圈（%1，透過 qtkeychain 接入，實際後端取決於目前系統）',
    '终端':
        '終端機',
    '终端配色':
        '終端機配色',
    '网络质量':
        '網路品質',
    '自适应窗口':
        '自動調整視窗',
    '色深':
        '色彩深度',
    '获得焦点即抓取':
        '取得焦點即抓取',
    '视频编码':
        '視訊編碼',
    '超过 3 行或含换行时提示，防误粘命令':
        '超過 3 行或含換行時提示，避免誤貼命令',
    '运行时':
        '執行階段',
    '远程音频（远端声音在本机播放）':
        '遠端音訊（遠端聲音在本機播放）',
    '连接与分组':
        '連線與群組',
    '连接与分组 · %1 台 · %2 组':
        '連線與群組 · %1 台 · %2 個群組',
    '选中即复制':
        '選取即複製',
    '选择目录…':
        '選擇目錄…',
    '选择要共享给远端的目录':
        '選擇要分享給遠端的目錄',
    '配置':
        '設定',
    '释放键固定为 Ctrl+Alt+Enter，不可改':
        '釋放鍵固定為 Ctrl+Alt+Enter，無法變更',
    '重置':
        '重設',
    '键鼠抓取':
        '鍵盤滑鼠抓取',
    '驱动器重定向':
        '磁碟機重導向',
    '默认缩放':
        '預設縮放',
}
