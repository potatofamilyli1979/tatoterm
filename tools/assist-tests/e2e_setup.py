# 远程协助端到端测试的固定装置：两个用户 + 一个团队 + 双方偏好。
#
# 用 manage.py shell 跑：
#   ./.venv/bin/python manage.py shell --settings=config.settings.dev < /tmp/assist_e2e_setup.py
# 最后一行打印 JSON（团队 id / 邮箱 / 密码），给测试程序当参数用。
import json

from django.utils import timezone

from accounts.models import User
from assist.models import AssistPreference, AssistSession
from teams.models import Message, Team, TeamMembership

PASSWORD = "e2e-assist-2026"
OWNER_EMAIL = "e2e-owner@tatoterm.test"
HELPER_EMAIL = "e2e-helper@tatoterm.test"


def ensure_user(email, nickname):
    user, _ = User.objects.get_or_create(email=email, defaults={"nickname": nickname})
    # 登录接口只认 is_active 的账号（见 accounts 那边），而且密码要每次重设成
    # 固定值——不然上一轮跑完留下的哈希对不上，测试会以"登录失败"这种看不出
    # 原因的方式失败。
    user.is_active = True
    user.nickname = nickname
    user.set_password(PASSWORD)
    user.save()
    return user


owner = ensure_user(OWNER_EMAIL, "端到端主人")
helper = ensure_user(HELPER_EMAIL, "端到端协助方")

team = Team.objects.filter(name="E2E 协助团队", deleted_at__isnull=True).first()
if team is None:
    team = Team.objects.create(name="E2E 协助团队", created_by=owner)
for user in (owner, helper):
    TeamMembership.objects.update_or_create(
        team=team,
        user=user,
        defaults={
            "role": "member",
            "status": "active",
            "joined_at": timezone.now(),
            "deleted_at": None,
        },
    )


def set_pref(user, **fields):
    pref, _ = AssistPreference.objects.get_or_create(user=user)
    for key, value in fields.items():
        setattr(pref, key, value)
    pref.save()


# 主人必须显式允许被协助（accept 那一刻会查），默认是 False。
set_pref(owner, allow_being_assisted=True, allow_assisting_others=True, default_scope="control")
# 协助方必须允许协助他人（发起邀请那一刻会查）。
set_pref(helper, allow_being_assisted=True, allow_assisting_others=True)

# 清掉上一轮留下的邀请/会话：不清的话"待我处理的邀请"列表里会堆着旧会话，
# 测试拿到哪一条就说不准了。
old = AssistSession.objects.filter(owner=owner, helper=helper)
Message.objects.filter(category="assist", from_user=owner).delete()
old.delete()

print(json.dumps({"team": str(team.id), "owner": OWNER_EMAIL, "helper": HELPER_EMAIL, "password": PASSWORD}))
