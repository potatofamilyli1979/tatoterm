"""第七批：团队（列表、详情、建团队、邀请成员、标签）。

EN 逐条手写；TW 只写要在 opencc s2twp 底稿之上覆盖的台湾用语
（创建→建立、审批→審核、发送→傳送、邮件→電子郵件、可选→選填…）。
"""

EN = {
    # ---------- CreateTeamDialog ----------
    "创建团队": "Create team",
    "团队名称": "Team name",
    "组织": "Organization",
    "描述": "Description",
    "加入方式": "Join policy",
    "需审批": "Requires approval",
    "仅邀请": "Invite only",
    "你将成为管理员": "You will become the administrator",
    "取消": "Cancel",
    "创建": "Create",
    "编辑资料": "Edit details",
    "加入方式改动只影响新的申请": "Changing the join policy only affects new requests",
    "保存": "Save",

    # ---------- InviteMembersDialog ----------
    "邀请成员 · %1": "Invite members · %1",
    "邀请成员": "Invite members",
    "回车添加下一个…": "Press Enter to add the next one…",
    "邮箱地址": "Email address",
    "一句话说明来意": "One line explaining why",
    "附言（可选）": "Note (optional)",
    "邮箱未注册时，服务端发注册邀请邮件；对方注册后邀请自动出现在其消息中心。":
        "If the email address is not registered, the server sends a sign-up invitation; "
        "once the person registers, the invitation appears automatically in their message center.",
    "0 个地址": "0 addresses",
    "发送邀请": "Send invitations",
    "%1 个地址": "%1 addresses",

    # ---------- RemovableTagLabel ----------
    "点击移除": "Click to remove",

    # ---------- TeamDetailPanel ----------
    "从左侧选择一个团队查看详情": "Select a team on the left to see its details",
    "在消息中处理 ▸": "Handle in Messages ▸",
    "成员": "Members",
    "邮箱": "Email",
    "角色": "Role",
    "加入时间": "Joined",
    "操作": "Actions",
    "管理员": "Administrator",
    "%1 · %2 人 · 创建于 %3": "%1 · %2 members · created on %3",
    "待处理申请 %1": "%1 pending requests",
    "%1 人 · %2 人待接受": "%1 members · %2 awaiting acceptance",
    "解散团队": "Disband team",
    "退出团队": "Leave team",
    "解散后 %1 篇共享文档将全部失去访问，且无法恢复，确定要解散这个团队吗？":
        "After disbanding, access to all %1 shared documents will be lost and cannot be restored. "
        "Disband this team?",
    "退出后将无法访问这个团队共享的文档，确定要退出吗？":
        "After leaving you will no longer be able to access documents shared by this team. Leave it?",
    "我": "Me",
    "待接受": "Awaiting acceptance",
    "已邀请 %1 天": "Invited %1 days ago",
    "撤回": "Withdraw",
    "移除": "Remove",
    "移除成员": "Remove member",
    "确定要把这位成员移出团队吗？": "Remove this member from the team?",

    # ---------- TeamListPanel ----------
    "搜索团队": "Search teams",
    "我的团队": "My teams",
    "搜索结果 · %1": "Search results · %1",
    "%1 · %2 人": "%1 · %2 members",
    "申请中": "Request pending",
    "申请加入": "Request to join",

    # ---------- TeamRowWidget ----------
    ("TeamRowWidget", "成员"): "Member",
    "%1 · %2 人 · %3 篇共享": "%1 · %2 members · %3 shared",
}

TW = {
    # ---------- CreateTeamDialog ----------
    "创建团队": "建立團隊", "团队名称": "團隊名稱", "组织": "組織", "描述": "說明",
    "需审批": "需審核", "仅邀请": "僅限邀請", "你将成为管理员": "你將成為管理員",
    "创建": "建立", "编辑资料": "編輯資料",
    "加入方式改动只影响新的申请": "加入方式改動只影響新的申請", "保存": "儲存",

    # ---------- InviteMembersDialog ----------
    "邀请成员 · %1": "邀請成員 · %1", "邀请成员": "邀請成員",
    "回车添加下一个…": "按 Enter 新增下一個…", "邮箱地址": "電子郵件地址",
    "一句话说明来意": "一句話說明來意", "附言（可选）": "附註（選填）",
    "邮箱未注册时，服务端发注册邀请邮件；对方注册后邀请自动出现在其消息中心。":
        "電子郵件未註冊時，伺服器會寄送註冊邀請郵件；對方註冊後，邀請會自動出現在他的訊息中心。",
    "0 个地址": "0 個地址", "发送邀请": "傳送邀請", "%1 个地址": "%1 個地址",

    # ---------- RemovableTagLabel ----------
    "点击移除": "點擊移除",

    # ---------- TeamDetailPanel ----------
    "从左侧选择一个团队查看详情": "從左側選擇一個團隊查看詳細資料",
    "在消息中处理 ▸": "在訊息中處理 ▸", "成员": "成員", "邮箱": "電子郵件",
    "加入时间": "加入時間", "管理员": "管理員",
    "%1 · %2 人 · 创建于 %3": "%1 · %2 人 · 建立於 %3",
    "解散团队": "解散團隊", "退出团队": "退出團隊",
    "解散后 %1 篇共享文档将全部失去访问，且无法恢复，确定要解散这个团队吗？":
        "解散後 %1 篇分享文件將全部失去存取權，且無法復原，確定要解散這個團隊嗎？",
    "退出后将无法访问这个团队共享的文档，确定要退出吗？":
        "退出後將無法存取這個團隊分享的文件，確定要退出嗎？",
    "已邀请 %1 天": "已邀請 %1 天", "移除成员": "移除成員",
    "确定要把这位成员移出团队吗？": "確定要把這位成員移出團隊嗎？",

    # ---------- TeamListPanel ----------
    "搜索团队": "搜尋團隊", "创建团队": "建立團隊", "我的团队": "我的團隊",
    "搜索结果 · %1": "搜尋結果 · %1", "申请中": "申請中",

    # ---------- TeamRowWidget ----------
    "%1 · %2 人 · %3 篇共享": "%1 · %2 人 · %3 篇分享",
}
