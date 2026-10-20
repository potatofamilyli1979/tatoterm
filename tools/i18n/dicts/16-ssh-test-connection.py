"""本批新增字符串的译文词典（纯数据，由 tools/i18n/fill_all.py 读取）。

「测试连接」弹窗（连接管理 · 新建/编辑 SSH 连接）与它的连接测试器。
EN 是逐条手写的英文；TW 是在 opencc s2twp 底稿之上、按台湾软件用语
人工覆盖的那部分（opencc 只做简繁字形转换，不管地区用词）。
"""

EN = {
    # ── SshConnectionTester ──
    '未知错误': 'Unknown error',
    '开始测试 %1': 'Starting test %1',
    '测试已取消': 'Test cancelled',
    '连接成功 · 总耗时 %1 秒': 'Connected · %1 s total',
    '无法创建 SSH 会话': 'Cannot create an SSH session',
    '读取 ~/.ssh/config 失败，忽略：%1': 'Failed to read ~/.ssh/config, ignoring: %1',
    '经代理 %1 连接 %2:%3 …': 'Connecting to %2:%3 through proxy %1 …',
    '通过代理连接失败：%1': 'Connection through the proxy failed: %1',
    '代理握手完成': 'Proxy handshake completed',
    '无法把代理连接交给 libssh：%1': 'Cannot hand the proxy connection to libssh: %1',
    '经跳板机 %1 连接 …': 'Connecting through jump host %1 …',
    '无法连接到 %1:%2：%3': 'Cannot connect to %1:%2: %3',
    'TCP 连接与 SSH 握手完成（%1 ms）%2': 'TCP connection and SSH handshake completed (%1 ms)%2',
    '主机指纹已验证（known_hosts）%1': 'Host key verified (known_hosts)%1',
    '主机指纹校验出错：%1': 'Host key verification failed: %1',
    '主机指纹需要确认：%1': 'Host key needs confirmation: %1',
    '已取消：未确认主机指纹': 'Cancelled: host key not confirmed',
    '写入 known_hosts 失败：%1': 'Failed to write known_hosts: %1',
    '主机指纹已写入 known_hosts': 'Host key written to known_hosts',
    '服务器允许免认证登录（none 方式通过）':
        'The server allows login without authentication (none method succeeded)',
    '服务器允许的认证方式：%1': 'Authentication methods offered by the server: %1',
    '使用私钥：%1': 'Using private key: %1',
    '公钥认证成功（%1 ms）': 'Public key authentication succeeded (%1 ms)',
    '公钥认证未通过：%1': 'Public key authentication failed: %1',
    '没有可用的密码，跳过密码认证': 'No password available, skipping password authentication',
    '密码认证成功（%1 ms）': 'Password authentication succeeded (%1 ms)',
    '密码认证未通过：%1': 'Password authentication failed: %1',
    '键盘交互认证成功（%1 ms）': 'Keyboard-interactive authentication succeeded (%1 ms)',
    '认证失败：%1（请检查用户名、私钥路径/权限，或者密码）':
        'Authentication failed: %1 (check the username, private key path/permissions, or password)',
    '无法创建会话通道：%1': 'Cannot create a session channel: %1',
    '认证已通过，但服务器不允许打开会话通道：%1':
        'Authentication succeeded, but the server refused to open a session channel: %1',
    '会话通道可用（%1 ms）': 'Session channel is usable (%1 ms)',

    # ── SshTestDialog ──
    '测试连接': 'Test connection',
    '测试目标：%1': 'Target: %1',
    '重新测试': 'Test again',
    '取消': 'Cancel',
    '正在测试连接…': 'Testing connection…',
    '关闭': 'Close',
    '✓ 连接成功': '✓ Connected',
    '✗ 连接失败': '✗ Connection failed',
    '正在取消…': 'Cancelling…',
    '第一次连接这台主机，无法验证它的身份。\n\n指纹：%1\n\n要信任并继续吗？':
        'Connecting to this host for the first time; its identity cannot be verified.\n\n'
        'Fingerprint: %1\n\nTrust it and continue?',
    '⚠ 这台主机的指纹**变了**。\n\n新指纹：%1\n\n这可能是服务器重装过，也可能是有人在中间冒充它。不确定的话请先跟管理员核对指纹，不要继续。':
        '⚠ The host key of this machine **changed**.\n\nNew fingerprint: %1\n\n'
        'This may mean the server was reinstalled, or someone may be impersonating it. '
        'If unsure, check the fingerprint with your administrator first and do not continue.',
    '这台主机换了一种密钥类型，本地记录的是另一种。\n\n指纹：%1\n\n同样可能是中间人。要继续吗？':
        'This host now offers a different key type than the one recorded locally.\n\n'
        'Fingerprint: %1\n\nThis may also be a man-in-the-middle. Continue?',
    '无法校验主机指纹。要继续吗？': 'Cannot verify the host key. Continue?',
    '主机身份确认': 'Confirm host identity',

    # ── ConnectionDialog ──
    '请先填写主机地址。': 'Enter the host address first.',
    '要经代理测试，请先填写代理主机和端口。':
        'To test through a proxy, enter the proxy host and port first.',
}

TW = {
    # ── SshConnectionTester ──
    '未知错误': '未知錯誤',
    '开始测试 %1': '開始測試 %1',
    '测试已取消': '測試已取消',
    '连接成功 · 总耗时 %1 秒': '連線成功 · 總耗時 %1 秒',
    '无法创建 SSH 会话': '無法建立 SSH 工作階段',
    '读取 ~/.ssh/config 失败，忽略：%1': '讀取 ~/.ssh/config 失敗，忽略：%1',
    '经代理 %1 连接 %2:%3 …': '經代理 %1 連線 %2:%3 …',
    '通过代理连接失败：%1': '經代理連線失敗：%1',
    '无法把代理连接交给 libssh：%1': '無法把代理連線交給 libssh：%1',
    '经跳板机 %1 连接 …': '經跳板機 %1 連線 …',
    '无法连接到 %1:%2：%3': '無法連線到 %1:%2：%3',
    'TCP 连接与 SSH 握手完成（%1 ms）%2': 'TCP 連線與 SSH 握手完成（%1 ms）%2',
    '主机指纹已验证（known_hosts）%1': '主機指紋已驗證（known_hosts）%1',
    '主机指纹校验出错：%1': '主機指紋驗證出錯：%1',
    '主机指纹需要确认：%1': '主機指紋需要確認：%1',
    '已取消：未确认主机指纹': '已取消：未確認主機指紋',
    '写入 known_hosts 失败：%1': '寫入 known_hosts 失敗：%1',
    '主机指纹已写入 known_hosts': '主機指紋已寫入 known_hosts',
    '服务器允许免认证登录（none 方式通过）': '伺服器允許免認證登入（none 方式通過）',
    '服务器允许的认证方式：%1': '伺服器允許的認證方式：%1',
    '使用私钥：%1': '使用私鑰：%1',
    '公钥认证成功（%1 ms）': '公開金鑰認證成功（%1 ms）',
    '公钥认证未通过：%1': '公開金鑰認證未通過：%1',
    '没有可用的密码，跳过密码认证': '沒有可用的密碼，跳過密碼認證',
    '密码认证成功（%1 ms）': '密碼認證成功（%1 ms）',
    '密码认证未通过：%1': '密碼認證未通過：%1',
    '键盘交互认证成功（%1 ms）': '鍵盤互動認證成功（%1 ms）',
    '认证失败：%1（请检查用户名、私钥路径/权限，或者密码）':
        '認證失敗：%1（請檢查使用者名稱、私鑰路徑/權限，或密碼）',
    '无法创建会话通道：%1': '無法建立工作階段通道：%1',
    '认证已通过，但服务器不允许打开会话通道：%1':
        '認證已通過，但伺服器不允許開啟工作階段通道：%1',
    '会话通道可用（%1 ms）': '工作階段通道可用（%1 ms）',

    # ── SshTestDialog ──
    '测试连接': '測試連線',
    '测试目标：%1': '測試目標：%1',
    '重新测试': '重新測試',
    '正在测试连接…': '正在測試連線…',
    '关闭': '關閉',
    '✓ 连接成功': '✓ 連線成功',
    '✗ 连接失败': '✗ 連線失敗',
    '正在取消…': '正在取消…',
    '第一次连接这台主机，无法验证它的身份。\n\n指纹：%1\n\n要信任并继续吗？':
        '第一次連線這台主機，無法驗證它的身分。\n\n指紋：%1\n\n要信任並繼續嗎？',
    '⚠ 这台主机的指纹**变了**。\n\n新指纹：%1\n\n这可能是服务器重装过，也可能是有人在中间冒充它。不确定的话请先跟管理员核对指纹，不要继续。':
        '⚠ 這台主機的指紋**變了**。\n\n新指紋：%1\n\n'
        '這可能是伺服器重裝過，也可能是有人在中間冒充它。不確定的話請先跟管理員核對指紋，不要繼續。',
    '这台主机换了一种密钥类型，本地记录的是另一种。\n\n指纹：%1\n\n同样可能是中间人。要继续吗？':
        '這台主機換了一種金鑰類型，本機記錄的是另一種。\n\n指紋：%1\n\n同樣可能是中間人。要繼續嗎？',
    '无法校验主机指纹。要继续吗？': '無法驗證主機指紋。要繼續嗎？',
    '主机身份确认': '主機身分確認',

    # ── ConnectionDialog ──
    '请先填写主机地址。': '請先填寫主機位址。',
    '要经代理测试，请先填写代理主机和端口。': '要經代理測試，請先填寫代理主機和連接埠。',
}
