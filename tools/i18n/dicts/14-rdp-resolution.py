"""第十四批：RDP 的"分辨率"设置项（HiDPI 上远程文字太小的那个问题）。

EN 逐条手写；TW 只写要在 opencc s2twp 底稿之上覆盖的台湾用语（这一批里
分辨率→解析度、缩放→縮放、截图里的 物理→實體 都是台湾用法）。
"""

EN = {
    "分辨率": "Resolution",
    "跟随本机 · 文字大小正常": "Follow this machine · normal text size",
    "本机物理分辨率 · 最清晰": "This machine's physical resolution · sharpest",
    "本机开了 HiDPI 缩放时（比如 200%），选“跟随本机”远程文字才是正常大小，"
    "画面由本机放大、会略糊；选“物理分辨率”则 1:1 最清晰但文字偏小。"
    "Win7 服务端不支持按 DPI 缩放，只有这两种取舍。下次连接生效。":
        "When this machine uses HiDPI scaling (say 200%), choose \"Follow this machine\" "
        "so the remote text is at its normal size — the picture is then scaled up locally and "
        "looks slightly soft. Choosing \"physical resolution\" gives a 1:1, sharpest picture but "
        "smaller text. A Windows 7 host cannot scale by DPI, so these are the only two options. "
        "Takes effect on the next connection.",
}

TW = {
    "分辨率": "解析度",
    "跟随本机 · 文字大小正常": "跟隨本機 · 文字大小正常",
    "本机物理分辨率 · 最清晰": "本機實體解析度 · 最清晰",
    "本机开了 HiDPI 缩放时（比如 200%），选“跟随本机”远程文字才是正常大小，"
    "画面由本机放大、会略糊；选“物理分辨率”则 1:1 最清晰但文字偏小。"
    "Win7 服务端不支持按 DPI 缩放，只有这两种取舍。下次连接生效。":
        "本機開了 HiDPI 縮放時（例如 200%），選「跟隨本機」遠端文字才是正常大小，"
        "畫面由本機放大、會略糊；選「實體解析度」則 1:1 最清晰但文字偏小。"
        "Win7 伺服端不支援按 DPI 縮放，只有這兩種取捨。下次連線生效。",
}
