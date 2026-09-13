#pragma once

#include <QString>

// 消息中心的数据形状——对应设计稿(7a "04 消息中心")的消息类别。Phase 8c
// 接了真实服务端同步(server/teams/models.py 的 Message)，但服务端把
// recipient 永远强制成当前登录用户(见 server/teams/serializers.py 的注释：
// MessageSerializer 压根不暴露这个字段)——也就是说客户端只能创建/编辑"发给
// 自己的"消息，没有办法真的推一条消息给另一个用户。这一轮团队邀请/申请这类
// 跨用户通知因此没有真实的投递通道，MessageStore 用"从同步下来的
// TeamMembership 状态里合成"这个办法兜底，见 messagestore.h/.cpp 的注释和
// core/syncclient.cpp 里更详细的说明。
//
// **Assist(远程协助)是第五类，追加在枚举末尾**：消息中心那排分类筛选按钮的 id 是
// "枚举值 + 1"(见 messagecenterdialog.cpp)，把新值插在中间会让已有的 id 全部错位。
// 它跟邀请/申请不一样：那条消息是**服务端**在发起协助时创建的
// (server/assist/api.py 的 AssistRequestView)，不需要客户端合成，客户端只负责
// 显示 + 给一个"接受并加入"的入口。
enum class MessageCategory { Invite, Apply, Share, System, Assist };

QString messageCategoryCode(MessageCategory category); // "invite"/"apply"/"share"/"system"/"assist"
MessageCategory messageCategoryFromCode(const QString &code);

struct Message
{
    QString id;
    MessageCategory category = MessageCategory::System;
    QString title;
    QString body;
    qint64 timestamp = 0; // epoch ms
    QString teamId;       // Invite/Apply 相关，其余类别为空
    QString fromEmail;    // 触发这条消息的人，System 类别为空
    QString fromName;     // 同上，展示用的名字(fromEmail 有时没注册、没有名字)
    bool read = false;
    bool resolved = false;    // Invite/Apply 是否已经处理过(接受/拒绝/同意/拒绝)
    QString resolutionText;   // 处理完的结论文案，例如"已接受"/"已拒绝 · 理由"；未处理时为空

    qint64 updatedAt = 0; // LWW 依据，本地铸造/每次改动都要打新
    // 这条消息有没有在服务端存在过——决定 remove()/clearRead() 要不要留
    // 一条墓碑，跟 TeamMember::synced 是同一个用途。
    bool synced = false;
};
