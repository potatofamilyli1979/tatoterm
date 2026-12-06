"""第二十七批：密钥口令管理 + SSH agent/FIDO2 可见性（P2 安全）。

EN 逐条手写；TW 用台湾用语（金鑰、口令、鑰匙圈、連線、硬體）。
"""

EN = {
    "无法运行 ssh-add（系统没有 OpenSSH 客户端？）":
        "Cannot run ssh-add (is an OpenSSH client installed?)",
    "ssh-agent 不可用（SSH_AUTH_SOCK 没有设置？）":
        "ssh-agent is unavailable (is SSH_AUTH_SOCK set?)",
    "口令": "Passphrase",
    "设置口令…": "Set passphrase…",
    "忘记口令": "Forget passphrase",
    "SSH Agent / 硬件密钥（FIDO2）": "SSH agent / hardware keys (FIDO2)",
    "注释": "Comment",
    "刷新 agent 列表": "Refresh agent list",
    "已保存": "Saved",
    "未保存": "Not saved",
    "口令已存入系统密钥链，连接时自动使用":
        "The passphrase is stored in the system keychain and used automatically when connecting.",
    "私钥有口令但没有保存；点「设置口令…」":
        "This private key has a passphrase that is not saved; click \"Set passphrase…\".",
    "设置私钥口令": "Set private key passphrase",
    "输入 %1 的口令：": "Enter the passphrase for %1:",
    "口令不能为空": "The passphrase cannot be empty",
    "要清除已保存的口令，请用「忘记口令」。":
        "To remove a saved passphrase, use \"Forget passphrase\".",
    "口令验证失败": "Passphrase verification failed",
    "从系统密钥链删除 %1 的口令？下次连接需要重新输入/导入。":
        "Remove the passphrase for %1 from the system keychain? You will need to re-enter or import it "
        "next time.",
    "SSH agent 不可用：%1": "SSH agent unavailable: %1",
    "SSH agent 里没有密钥。FIDO2/SK 密钥的私钥在硬件里，需要先加入 ssh-agent"
    "（例如 ssh-add ~/.ssh/id_ed25519_sk）。注意：当前 libssh 后端的 agent 认证在"
    "部分环境仍不可用，硬件密钥连接可能失败，请先用连接测试确认。":
        "There are no keys in the SSH agent. FIDO2/SK private keys live on the hardware and must be "
        "added to ssh-agent first (e.g. ssh-add ~/.ssh/id_ed25519_sk). Note: agent authentication in "
        "the current libssh backend is still unavailable in some environments; hardware-key "
        "connections may fail, so verify with a connection test first.",
    "agent 里有 %1 把密钥%2。FIDO2/SK 的私钥在硬件里；当前 libssh 后端的 agent "
    "认证仍有限制，硬件密钥连接可能失败。":
        "The agent has %1 key(s)%2. FIDO2/SK private keys live on the hardware; agent authentication "
        "in the current libssh backend is still limited, so hardware-key connections may fail.",
    "（含硬件密钥）": " (including hardware keys)",
    "认证失败：%1。如果私钥有口令，请到 设置 › 安全与密钥链 › SSH 密钥 "
    "里设置口令，或把密钥加入 ssh-agent（FIDO2/SK 需要 agent）。":
        "Authentication failed: %1. If the private key has a passphrase, set it under Settings › "
        "Security & Keychain › SSH keys, or add the key to ssh-agent (FIDO2/SK requires an agent).",
}

TW = {
    "无法运行 ssh-add（系统没有 OpenSSH 客户端？）":
        "無法執行 ssh-add（系統沒有 OpenSSH 用戶端？）",
    "ssh-agent 不可用（SSH_AUTH_SOCK 没有设置？）":
        "ssh-agent 無法使用（SSH_AUTH_SOCK 沒有設定？）",
    "口令": "口令",
    "设置口令…": "設定口令…",
    "忘记口令": "忘記口令",
    "SSH Agent / 硬件密钥（FIDO2）": "SSH Agent / 硬體金鑰（FIDO2）",
    "注释": "註解",
    "刷新 agent 列表": "重新整理 agent 清單",
    "已保存": "已儲存",
    "未保存": "未儲存",
    "口令已存入系统密钥链，连接时自动使用":
        "口令已存入系統鑰匙圈，連線時自動使用。",
    "私钥有口令但没有保存；点「设置口令…」":
        "私鑰有口令但沒有儲存；點「設定口令…」。",
    "设置私钥口令": "設定私鑰口令",
    "输入 %1 的口令：": "輸入 %1 的口令：",
    "口令不能为空": "口令不能為空",
    "要清除已保存的口令，请用「忘记口令」。":
        "要清除已儲存的口令，請用「忘記口令」。",
    "口令验证失败": "口令驗證失敗",
    "从系统密钥链删除 %1 的口令？下次连接需要重新输入/导入。":
        "從系統鑰匙圈刪除 %1 的口令？下次連線需要重新輸入/匯入。",
    "SSH agent 不可用：%1": "SSH agent 無法使用：%1",
    "SSH agent 里没有密钥。FIDO2/SK 密钥的私钥在硬件里，需要先加入 ssh-agent"
    "（例如 ssh-add ~/.ssh/id_ed25519_sk）。注意：当前 libssh 后端的 agent 认证在"
    "部分环境仍不可用，硬件密钥连接可能失败，请先用连接测试确认。":
        "SSH agent 裡沒有金鑰。FIDO2/SK 金鑰的私鑰在硬體裡，需要先加入 ssh-agent"
        "（例如 ssh-add ~/.ssh/id_ed25519_sk）。注意：目前 libssh 後端的 agent 認證在"
        "部分環境仍無法使用，硬體金鑰連線可能失敗，請先用連線測試確認。",
    "agent 里有 %1 把密钥%2。FIDO2/SK 的私钥在硬件里；当前 libssh 后端的 agent "
    "认证仍有限制，硬件密钥连接可能失败。":
        "agent 裡有 %1 把金鑰%2。FIDO2/SK 的私鑰在硬體裡；目前 libssh 後端的 agent "
        "認證仍有限制，硬體金鑰連線可能失敗。",
    "（含硬件密钥）": "（含硬體金鑰）",
    "认证失败：%1。如果私钥有口令，请到 设置 › 安全与密钥链 › SSH 密钥 "
    "里设置口令，或把密钥加入 ssh-agent（FIDO2/SK 需要 agent）。":
        "認證失敗：%1。如果私鑰有口令，請到 設定 › 安全與鑰匙圈 › SSH 金鑰 "
        "裡設定口令，或把金鑰加入 ssh-agent（FIDO2/SK 需要 agent）。",
}
