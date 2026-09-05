#!/usr/bin/env python3
"""联调测试用:按 cmcc-host-recorder 的 auth.h 里约定的算法生成一个视频端口
鉴权 token(HMAC-SHA256,40 字节,输出为 80 位十六进制字符串,可以直接传给
cmcc_spice_poc 的 --video-token 参数)。

生产环境里这个 token 应该由 web 后端在下发连接信息的时候顺便算好,这个
脚本只是本地联调用的等价实现,方便你手动测试不用真的起一个 web 后端。

用法:
    python3 gen_token.py <secret-hex> <vm-id> [有效期秒数,默认120]

示例(跟下面测试步骤里的例子对应):
    python3 gen_token.py deadbeefcafebabe1122334455667788 win10-work
"""
import hmac
import hashlib
import struct
import sys
import time


def main():
    if len(sys.argv) < 3:
        print(__doc__, file=sys.stderr)
        sys.exit(1)

    secret = bytes.fromhex(sys.argv[1])
    vm_id = sys.argv[2].encode()
    ttl = int(sys.argv[3]) if len(sys.argv) > 3 else 120

    expiry = int(time.time()) + ttl
    message = vm_id + struct.pack(">q", expiry)
    mac = hmac.new(secret, message, hashlib.sha256).digest()
    token = struct.pack(">q", expiry) + mac

    print(token.hex())
    print(f"(vm-id={sys.argv[2]}, 有效期至 unix 时间戳 {expiry}, 也就是从现在起 {ttl} 秒内有效)",
          file=sys.stderr)


if __name__ == "__main__":
    main()
