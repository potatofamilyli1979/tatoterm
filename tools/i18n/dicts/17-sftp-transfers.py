"""第十七批：SFTP 传输队列、断点续传、远程文件编辑回传。

EN 逐条手写；TW 只写要在 opencc s2twp 底稿之上覆盖的台湾用语
（队列→佇列、传输→傳輸 等）。
"""

EN = {
    # ---------- SftpPanel：传输队列 ----------
    "排队中": "Queued",
    "续传中": "Resuming",
    "传输中": "Transferring",
    "完成": "Done",
    "失败": "Failed",
    "已取消": "Cancelled",
    "取消": "Cancel",
    "取消这一批传输里还没传完的部分": "Cancel what is left in this batch",
    "收起这个列表（正在传的文件会继续传）": "Hide this list (files already transferring keep going)",
    "从 %1 处续传": "Resumed from %1",
    "传输队列 · 剩余 %1 项": "Transfers · %1 remaining",
    "传输队列 · %1 项未完成": "Transfers · %1 not completed",
    "传输队列 · %1 项完成": "Transfers · %1 completed",

    # ---------- SftpPanel：远程文件编辑 ----------
    "编辑…": "Edit…",
    "编辑前下载失败：%1": "Could not download the file for editing: %1",
    "打不开编辑器，可以手动编辑这个副本：%1":
        "Could not open an editor; you can edit this copy manually: %1",
    "已打开 %1，保存后回传": "Opened %1; save it to upload your changes back",
    "已下载 %1 的编辑副本": "Downloaded an editable copy of %1",
    "回传 %1 失败：%2": "Could not upload %1 back: %2",
    "已回传 %1": "Uploaded %1 back",
    "无法编辑": "Cannot edit",
    "建不了临时目录，没法放编辑副本。":
        "Could not create a temporary directory to hold the editable copy.",
    "正在下载 %1 以便编辑…": "Downloading %1 for editing…",
    "编辑副本不见了：%1": "The editable copy is gone: %1",
    "松开上传到\n%1": "Drop to upload into\n%1",

    # ---------- SshWorker：续传 / 编辑回传的错误 ----------
    "远端文件 %1 已经不存在了，没有回传。": "Remote file %1 no longer exists; nothing was uploaded.",
    "远端文件 %1 在编辑期间被修改过，没有覆盖。重新打开编辑可以拿到最新内容。":
        "Remote file %1 was modified while you were editing, so it was not overwritten. "
        "Reopen it for editing to get the latest content.",
    "打不开远端文件 %1（续传）：%2": "Could not open remote file %1 (resume): %2",
    "无法定位到远端文件 %1 的第 %2 字节（续传）：%3":
        "Could not seek to byte %2 of remote file %1 (resume): %3",
    "无法定位到本地文件 %1 的第 %2 字节（续传）。":
        "Could not seek to byte %2 of local file %1 (resume).",
    "读不到远端文件 %1：%2": "Could not read remote file %1: %2",
    "写不了本地文件 %1（续传）：%2": "Could not write local file %1 (resume): %2",
}

TW = {
    "传输队列 · 剩余 %1 项": "傳輸佇列 · 剩餘 %1 項",
    "传输队列 · %1 项未完成": "傳輸佇列 · %1 項未完成",
    "传输队列 · %1 项完成": "傳輸佇列 · %1 項完成",
    "取消这一批传输里还没传完的部分": "取消這一批傳輸裡還沒傳完的部分",
    "从 %1 处续传": "從 %1 處續傳",
    "松开上传到\n%1": "放開以上傳到\n%1",
}
