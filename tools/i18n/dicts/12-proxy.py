"""第十二批：SSH 代理（SOCKS5 / HTTP CONNECT）。

EN 逐条手写；TW 只写要在 opencc s2twp 底稿之上覆盖的台湾用语——这一批里
「连接→連線」「服务器→伺服器」「端口→連接埠」「用户名→使用者名稱」
「密钥链→鑰匙圈」「保存→儲存」这些都跟本仓既有译法保持一致，不能只靠
opencc（它会把 连接 转成 連接）。
"""

EN = {
    # ---------- ConnectionDialog：代理分段 ----------
    "不使用代理": "No proxy",
    "代理": "Proxy",
    "目标服务器在境外、直连很慢或连不上时用代理；只有这条连接走代理，"
    "不影响本机其它程序。SSH 的代理与跳板机二选一。":
        "Use a proxy when the target server is overseas and a direct connection is slow or impossible; "
        "only this connection goes through the proxy, other programs on this machine are unaffected. "
        "For SSH, proxy and jump host are mutually exclusive.",
    "SPICE 只支持 HTTP 代理，且代理用户名/密码不能包含 @ : / ? # 或空格。":
        "SPICE supports HTTP proxies only, and the proxy username/password must not contain "
        "@ : / ? # or spaces.",
    "SPICE 只支持 HTTP 代理，请把代理改成 HTTP。": "SPICE supports HTTP proxies only; set the proxy to HTTP.",
    "SPICE 只支持 HTTP 代理，不支持 SOCKS5。请把这条连接的代理改成 HTTP，或者改成不使用代理。":
        "SPICE supports HTTP proxies only, not SOCKS5. Change this connection's proxy to HTTP, or to No proxy.",
    "SPICE 的 HTTP 代理不能使用带 @ : / ? # 或空格的代理用户名/密码。请改用不含这些字符的代理账号，或者不用代理。":
        "The SPICE HTTP proxy cannot be used with a proxy username/password containing "
        "@ : / ? # or spaces. Use an account without those characters, or no proxy.",
    "代理主机": "Proxy host",
    "代理用户名": "Proxy username",
    "代理密码": "Proxy password",
    "留空则沿用已保存的密码": "Leave empty to keep the saved password",
    "保存代理密码到系统密钥链": "Save proxy password to the system keychain",
    "请填写代理主机和端口，或者把代理改成不使用。":
        "Fill in the proxy host and port, or set the proxy back to No proxy.",

    # ---------- ProxyDialer：拨号与握手错误 ----------
    "Windows 上暂不支持通过代理连接": "Connecting through a proxy is not supported on Windows yet",
    "连接被拒绝": "Connection refused",
    "连接超时": "Connection timed out",
    "网络不可达": "Network unreachable",
    "主机不可达": "Host unreachable",
    "本机不允许连出": "Outgoing connection is not allowed from this machine",
    "无法解析代理服务器地址：%1": "Cannot resolve the proxy server address: %1",
    "代理服务器地址没有可用的解析结果": "No usable address found for the proxy server",
    "连不上代理服务器 %1:%2（%3）": "Cannot connect to the proxy server %1:%2 (%3)",
    "无法设置代理握手的超时": "Cannot set the timeout for the proxy handshake",
    "发 SOCKS5 问候给代理失败（网络中断或代理不应答）":
        "Failed to send the SOCKS5 greeting to the proxy (network dropped, or the proxy is not responding)",
    "代理对 SOCKS5 问候的应答不合法（可能这个地址不是 SOCKS5 代理）":
        "The proxy's reply to the SOCKS5 greeting is invalid (this address may not be a SOCKS5 proxy)",
    "代理不接受任何可用的认证方式": "The proxy does not accept any supported authentication method",
    "代理要求用户名/密码认证，请在这条连接里填写代理用户名和密码":
        "The proxy requires username/password authentication; fill in the proxy username and password for "
        "this connection",
    "发代理认证信息失败": "Failed to send the proxy credentials",
    "代理没有回应认证结果": "The proxy did not answer the authentication result",
    "代理用户名或密码不正确": "The proxy username or password is incorrect",
    "代理选择了不认识的认证方式（0x%1）": "The proxy chose an unknown authentication method (0x%1)",
    "目标主机名太长，SOCKS5 装不下": "The target host name is too long for SOCKS5",
    "发 SOCKS5 连接请求失败": "Failed to send the SOCKS5 connect request",
    "代理对 SOCKS5 连接请求的应答不合法": "The proxy's reply to the SOCKS5 connect request is invalid",
    "读取 SOCKS5 应答失败": "Failed to read the SOCKS5 reply",
    "代理返回了不认识的地址类型（0x%1）": "The proxy returned an unknown address type (0x%1)",
    "代理报告一般性失败": "The proxy reported a general failure",
    "代理的规则不允许连到该目标": "The proxy's rules do not allow connecting to that target",
    "代理报告网络不可达": "The proxy reported that the network is unreachable",
    "代理报告目标主机不可达": "The proxy reported that the target host is unreachable",
    "代理报告目标端口连接被拒绝": "The proxy reported that the target port refused the connection",
    "代理报告连接超时": "The proxy reported a connection timeout",
    "代理不支持 CONNECT 命令": "The proxy does not support the CONNECT command",
    "代理不支持这种地址类型": "The proxy does not support this address type",
    "代理返回了未知错误码（0x%1）": "The proxy returned an unknown error code (0x%1)",
    "发 HTTP CONNECT 请求给代理失败": "Failed to send the HTTP CONNECT request to the proxy",
    "代理的应答头过长，可能这个地址不是 HTTP 代理":
        "The proxy's response header is too long; this address may not be an HTTP proxy",
    "代理没有在超时时间内回应 HTTP CONNECT 请求":
        "The proxy did not answer the HTTP CONNECT request within the timeout",
    "代理在应答 HTTP CONNECT 请求时关闭了连接":
        "The proxy closed the connection while answering the HTTP CONNECT request",
    "代理的应答不是 HTTP：%1": "The proxy's response is not HTTP: %1",
    "代理要求认证（407），请在这条连接里填写代理用户名和密码":
        "The proxy requires authentication (407); fill in the proxy username and password for this connection",
    "代理拒绝了 CONNECT 请求：%1": "The proxy rejected the CONNECT request: %1",
    "代理配置不完整（缺少类型、地址或端口）":
        "The proxy configuration is incomplete (missing type, address or port)",

    # ---------- SshWorker ----------
    "通过代理连接失败：%1": "Connecting through the proxy failed: %1",
    "无法把代理连接交给 libssh：%1": "Cannot hand the proxied connection to libssh: %1",

    # ---------- VNC 本机中继（vncrelay.cpp / vncworker.cpp）----------
    "无法启动本机代理中继：%1": "Cannot start the local proxy relay: %1",
    "本机中继在 30 秒内没有等到 VNC 客户端连接":
        "The local relay did not get a VNC client connection within 30 seconds",
    "无法创建本机中继的监听 socket": "Cannot create the local relay listening socket",
    "无法绑定本机中继的监听地址（%1）": "Cannot bind the local relay listening address (%1)",
    "本机中继 listen 失败": "The local relay failed to listen",
    "无法取得本机中继的端口": "Cannot get the local relay's port",
}

TW = {
    # ---------- ConnectionDialog：代理分段 ----------
    "不使用代理": "不使用代理",
    "代理": "代理",
    "目标服务器在境外、直连很慢或连不上时用代理；只有这条连接走代理，"
    "不影响本机其它程序。SSH 的代理与跳板机二选一。":
        "目標伺服器在境外、直連很慢或連不上時用代理；只有這條連線走代理，"
        "不影響本機其它程式。SSH 的代理與跳板機二選一。",
    "SPICE 只支持 HTTP 代理，且代理用户名/密码不能包含 @ : / ? # 或空格。":
        "SPICE 只支援 HTTP 代理，且代理使用者名稱/密碼不能包含 @ : / ? # 或空格。",
    "SPICE 只支持 HTTP 代理，请把代理改成 HTTP。": "SPICE 只支援 HTTP 代理，請把代理改成 HTTP。",
    "SPICE 只支持 HTTP 代理，不支持 SOCKS5。请把这条连接的代理改成 HTTP，或者改成不使用代理。":
        "SPICE 只支援 HTTP 代理，不支援 SOCKS5。請把這條連線的代理改成 HTTP，或改成不使用代理。",
    "SPICE 的 HTTP 代理不能使用带 @ : / ? # 或空格的代理用户名/密码。请改用不含这些字符的代理账号，或者不用代理。":
        "SPICE 的 HTTP 代理不能使用帶 @ : / ? # 或空格的代理使用者名稱/密碼。請改用不含這些字元的代理帳號，或不用代理。",
    "代理主机": "代理主機",
    "代理用户名": "代理使用者名稱",
    "代理密码": "代理密碼",
    "留空则沿用已保存的密码": "留空則沿用已儲存的密碼",
    "保存代理密码到系统密钥链": "儲存代理密碼到系統鑰匙圈",
    "请填写代理主机和端口，或者把代理改成不使用。": "請填寫代理主機和連接埠，或把代理改成不使用。",

    # ---------- ProxyDialer ----------
    "Windows 上暂不支持通过代理连接": "Windows 上暫不支援透過代理連線",
    "连接被拒绝": "連線被拒絕",
    "连接超时": "連線逾時",
    "网络不可达": "網路不可達",
    "主机不可达": "主機不可達",
    "本机不允许连出": "本機不允許連出",
    "无法解析代理服务器地址：%1": "無法解析代理伺服器位址：%1",
    "代理服务器地址没有可用的解析结果": "代理伺服器位址沒有可用的解析結果",
    "连不上代理服务器 %1:%2（%3）": "連不上代理伺服器 %1:%2（%3）",
    "无法设置代理握手的超时": "無法設定代理握手的逾時",
    "发 SOCKS5 问候给代理失败（网络中断或代理不应答）":
        "傳送 SOCKS5 問候給代理失敗（網路中斷或代理無回應）",
    "代理对 SOCKS5 问候的应答不合法（可能这个地址不是 SOCKS5 代理）":
        "代理對 SOCKS5 問候的回應不合法（可能這個位址不是 SOCKS5 代理）",
    "代理不接受任何可用的认证方式": "代理不接受任何可用的認證方式",
    "代理要求用户名/密码认证，请在这条连接里填写代理用户名和密码":
        "代理要求使用者名稱/密碼認證，請在這條連線裡填寫代理使用者名稱和密碼",
    "发代理认证信息失败": "傳送代理認證資訊失敗",
    "代理没有回应认证结果": "代理沒有回應認證結果",
    "代理用户名或密码不正确": "代理使用者名稱或密碼不正確",
    "代理选择了不认识的认证方式（0x%1）": "代理選擇了不認識的認證方式（0x%1）",
    "目标主机名太长，SOCKS5 装不下": "目標主機名稱太長，SOCKS5 裝不下",
    "发 SOCKS5 连接请求失败": "傳送 SOCKS5 連線要求失敗",
    "代理对 SOCKS5 连接请求的应答不合法": "代理對 SOCKS5 連線要求的回應不合法",
    "读取 SOCKS5 应答失败": "讀取 SOCKS5 回應失敗",
    "代理返回了不认识的地址类型（0x%1）": "代理傳回了不認識的位址類型（0x%1）",
    "代理报告一般性失败": "代理回報一般性失敗",
    "代理的规则不允许连到该目标": "代理的規則不允許連到該目標",
    "代理报告网络不可达": "代理回報網路不可達",
    "代理报告目标主机不可达": "代理回報目標主機不可達",
    "代理报告目标端口连接被拒绝": "代理回報目標連接埠連線被拒絕",
    "代理报告连接超时": "代理回報連線逾時",
    "代理不支持 CONNECT 命令": "代理不支援 CONNECT 指令",
    "代理不支持这种地址类型": "代理不支援這種位址類型",
    "代理返回了未知错误码（0x%1）": "代理傳回了未知錯誤碼（0x%1）",
    "发 HTTP CONNECT 请求给代理失败": "傳送 HTTP CONNECT 要求給代理失敗",
    "代理的应答头过长，可能这个地址不是 HTTP 代理":
        "代理的回應標頭過長，可能這個位址不是 HTTP 代理",
    "代理没有在超时时间内回应 HTTP CONNECT 请求":
        "代理沒有在逾時時間內回應 HTTP CONNECT 要求",
    "代理在应答 HTTP CONNECT 请求时关闭了连接": "代理在回應 HTTP CONNECT 要求時關閉了連線",
    "代理的应答不是 HTTP：%1": "代理的回應不是 HTTP：%1",
    "代理要求认证（407），请在这条连接里填写代理用户名和密码":
        "代理要求認證（407），請在這條連線裡填寫代理使用者名稱和密碼",
    "代理拒绝了 CONNECT 请求：%1": "代理拒絕了 CONNECT 要求：%1",
    "代理配置不完整（缺少类型、地址或端口）": "代理設定不完整（缺少類型、位址或連接埠）",

    # ---------- SshWorker ----------
    "通过代理连接失败：%1": "透過代理連線失敗：%1",
    "无法把代理连接交给 libssh：%1": "無法把代理連線交給 libssh：%1",

    # ---------- VNC 本机中继 ----------
    "无法启动本机代理中继：%1": "無法啟動本機代理中繼：%1",
    "本机中继在 30 秒内没有等到 VNC 客户端连接":
        "本機中繼在 30 秒內沒有等到 VNC 用戶端連線",
    "无法创建本机中继的监听 socket": "無法建立本機中繼的監聽 socket",
    "无法绑定本机中继的监听地址（%1）": "無法綁定本機中繼的監聽位址（%1）",
    "本机中继 listen 失败": "本機中繼 listen 失敗",
    "无法取得本机中继的端口": "無法取得本機中繼的連接埠",
}
