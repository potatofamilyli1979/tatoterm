"""第二十六批：主机指纹变化强提示（P2 安全）。

EN 逐条手写；TW 用台湾用语（主機、指紋、金鑰、伺服器、信任）。
"""

EN = {
    "主机身份确认": "Confirm host identity",
    "第一次连接这台主机": "First connection to this host",
    "本地还没有这台主机的指纹记录。确认指纹和服务器管理员给的一致后，"
    "再信任并继续。":
        "There is no fingerprint on record for this host yet. Check that this fingerprint matches the one "
        "from the server administrator before trusting it.",
    "⚠ 这台主机的指纹变了": "⚠ This host's fingerprint has changed",
    "这可能是服务器重装/换了密钥，也可能是有人在中间冒充它。"
    "**默认拒绝**；只有在你已经通过另一个可信渠道核对过新指纹时，"
    "才勾选下面的确认框继续。":
        "The server may have been reinstalled or had its key replaced — or someone may be impersonating "
        "it. **The default is to reject.** Only check the box below after verifying the new fingerprint "
        "through another trusted channel.",
    "这台主机换了一种密钥类型": "This host switched key types",
    "本地记录的是另一种类型的密钥，无法直接比对。同样可能是中间人；"
    "核对新指纹之前不要继续。":
        "The local record has a different key type, so it cannot be compared directly. This may also be "
        "a MITM; do not continue before verifying the new fingerprint.",
    "无法校验主机指纹": "Unable to verify the host key",
    "无法完成指纹校验。不确定时请拒绝。": "The fingerprint check could not be completed. Reject if unsure.",
    "本地记录的旧指纹": "Previously recorded fingerprint",
    "服务器指纹": "Server fingerprint",
    "服务器当前的新指纹": "Server's current new fingerprint",
    "（读取不到）": "(unavailable)",
    "我已通过可信渠道核对新指纹，确认这不是中间人":
        "I verified the new fingerprint through a trusted channel and confirm this is not a MITM",
    "信任并记住这台主机（写入 known_hosts）": "Trust and remember this host (write to known_hosts)",
    "同时更新本地 known_hosts（以后不再提示这个新指纹）":
        "Also update the local known_hosts (don't warn about this new fingerprint again)",
    "拒绝": "Reject",
    "仍然继续": "Continue anyway",
}

TW = {
    "主机身份确认": "主機身分確認",
    "第一次连接这台主机": "第一次連線這台主機",
    "本地还没有这台主机的指纹记录。确认指纹和服务器管理员给的一致后，"
    "再信任并继续。":
        "本機還沒有這台主機的指紋記錄。確認指紋和伺服器管理員提供的一致後，再信任並繼續。",
    "⚠ 这台主机的指纹变了": "⚠ 這台主機的指紋變了",
    "这可能是服务器重装/换了密钥，也可能是有人在中间冒充它。"
    "**默认拒绝**；只有在你已经通过另一个可信渠道核对过新指纹时，"
    "才勾选下面的确认框继续。":
        "這可能是伺服器重裝/換了金鑰，也可能是有人在中間冒充它。**預設拒絕**；"
        "只有在你已經透過另一個可信管道核對過新指紋時，才勾選下面的確認框繼續。",
    "这台主机换了一种密钥类型": "這台主機換了一種金鑰類型",
    "本地记录的是另一种类型的密钥，无法直接比对。同样可能是中间人；"
    "核对新指纹之前不要继续。":
        "本機記錄的是另一種類型的金鑰，無法直接比對。同樣可能是中間人；核對新指紋之前不要繼續。",
    "无法校验主机指纹": "無法驗證主機指紋",
    "无法完成指纹校验。不确定时请拒绝。": "無法完成指紋驗證。不確定時請拒絕。",
    "本地记录的旧指纹": "本機記錄的舊指紋",
    "服务器指纹": "伺服器指紋",
    "服务器当前的新指纹": "伺服器目前的新指紋",
    "（读取不到）": "（讀取不到）",
    "我已通过可信渠道核对新指纹，确认这不是中间人":
        "我已透過可信管道核對新指紋，確認這不是中間人",
    "信任并记住这台主机（写入 known_hosts）": "信任並記住這台主機（寫入 known_hosts）",
    "同时更新本地 known_hosts（以后不再提示这个新指纹）":
        "同時更新本機 known_hosts（以後不再提示這個新指紋）",
    "拒绝": "拒絕",
    "仍然继续": "仍然繼續",
}
