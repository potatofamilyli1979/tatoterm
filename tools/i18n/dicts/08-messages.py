"""第八批：消息中心（消息列表、消息行、消息存储生成的通知文案）。

EN 逐条手写；TW 只写要在 opencc s2twp 底稿之上覆盖的台湾用语。
注意 `"昨天 "` 结尾有空格、`M月d日` 是 QDateTime 格式串，译文要能当格式串用。
"""

EN = {
    # ---------- MessageCenterDialog ----------
    "消息": "Messages",
    "全部标为已读": "Mark all as read",
    "搜索消息": "Search messages",
    "全部": "All",
    "邀请": "Invitations",
    "申请": "Requests",
    "共享": "Shared",
    "系统": "System",
    "保留 90 天": "Kept for 90 days",
    "清空已读": "Clear read messages",
    "%1 条未读": "%1 unread",
    "%1 条": "%1",

    # ---------- MessageRowWidget ----------
    ("MessageRowWidget", "邀请"): "Invitation",
    ("MessageRowWidget", "申请"): "Request",
    "昨天 ": "Yesterday ",
    "M月d日": "MMM d",
    "拒绝理由（可选）": "Reason for declining (optional)",
    "拒绝": "Decline",
    "同意": "Approve",
    "接受": "Accept",
    "在知识库中打开": "Open in the knowledge base",
    "版本": "Version",
    "查看并升级": "View and upgrade",

    # ---------- MessageStore ----------
    "已接受": "Accepted",
    "已拒绝": "Declined",
    "已拒绝 · %1": "Declined · %1",
    "已同意": "Approved",
    "你收到一条团队邀请": "You have received a team invitation",
    "%1 邀请你加入": "%1 invited you to join",
    "请到\"团队\"页查看详情后接受或拒绝。":
        "Go to the \"Teams\" page to see the details and accept or decline.",
}

TW = {
    # ---------- MessageCenterDialog ----------
    "消息": "訊息", "全部标为已读": "全部標為已讀", "搜索消息": "搜尋訊息",
    "共享": "分享", "清空已读": "清除已讀", "%1 条未读": "%1 則未讀", "%1 条": "%1 則",

    # ---------- MessageRowWidget ----------
    "共享": "分享", "邀请": "邀請", "申请": "申請",
    "拒绝理由（可选）": "拒絕理由（選填）", "拒绝": "拒絕",
    "在知识库中打开": "在知識庫中開啟", "查看并升级": "查看並升級",

    # ---------- MessageStore ----------
    "已拒绝": "已拒絕", "已拒绝 · %1": "已拒絕 · %1",
    "你收到一条团队邀请": "你收到一則團隊邀請",
    "请到\"团队\"页查看详情后接受或拒绝。":
        "請到「團隊」頁查看詳細資料後接受或拒絕。",
}
