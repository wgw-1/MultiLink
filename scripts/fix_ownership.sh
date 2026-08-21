#!/usr/bin/env bash
# ============================================================
# 修复系统文件属主（VM 镜像整体被错误打包为 nobody:nogroup）
# 症状: sudo / pkexec 报 "must be owned by uid 0 ..." 或 "must be setuid root"
# 本脚本离线可用（不需要网络），可在恢复模式 root 提示符下执行。
#
# 用法（任选其一）:
#   方法A: 开机进 GRUB → Advanced options → Recovery mode
#          → "root - Drop to root shell prompt"
#          → mount -o remount,rw /
#          → bash scripts/fix_ownership.sh
#   方法B: 图形界面（若 pkexec 已修好）:
#          pkexec bash -c 'bash /home/wgw/projects/MultiLink/scripts/fix_ownership.sh'
# ============================================================
set -u

if [ "$(id -u)" -ne 0 ]; then
    echo "!! 必须用 root 运行。见脚本头部说明。"
    exit 1
fi
ROOT=/home/wgw/projects/MultiLink

echo "[1/4] 修复关键 setuid 程序（sudo / pkexec / su / passwd / mount ...）"
for f in \
    /usr/bin/sudo.ws /usr/lib/cargo/bin/sudo /usr/bin/sudo-rs \
    /usr/bin/sudoedit /usr/bin/sudoreplay.ws \
    /etc/sudoers /etc/alternatives/sudo /etc/alternatives/sudoedit \
    /usr/bin/pkexec /usr/bin/pkcheck /usr/bin/pkttyagent \
    /bin/su /usr/bin/passwd /usr/bin/mount /usr/bin/umount \
    /usr/bin/chsh /usr/bin/chfn /usr/bin/newgrp /usr/bin/gpasswd \
    /bin/ping /usr/bin/sudo \
    ; do
    [ -e "$f" ] && chown root:root "$f" 2>/dev/null
done
chmod 4755 /usr/bin/sudo.ws /usr/lib/cargo/bin/sudo /usr/bin/sudo-rs \
           /usr/bin/pkexec /bin/su /usr/bin/passwd /usr/bin/mount \
           /usr/bin/umount /usr/bin/chsh /usr/bin/chfn /usr/bin/newgrp \
           /usr/bin/gpasswd /bin/ping 2>/dev/null
chmod 440 /etc/sudoers 2>/dev/null
echo "    完成。"

echo "[2/4] 用 dpkg 数据库找出所有属主异常的包文件并改为 root:root（离线）"
COUNT=0
while read -r f; do
    [ -n "$f" ] || continue
    chown root:root "$f" 2>/dev/null && COUNT=$((COUNT+1))
done < <(dpkg --verify -a 2>/dev/null | grep -E '^.{4}[UG]' | cut -c16-)
echo "    已修正 $COUNT 个文件属主。（个别本应属 daemon 的文件也会变为 root，功能无碍）"

echo "[3/4] 修复孤儿文件（uid/gid 在 /etc/passwd /etc/group 中不存在）"
find / -xdev \( -path /proc -o -path /sys -o -path /dev -o -path /run \
    -o -path /tmp -o -path /var/run -o -path /var/lock \) -prune \
    -o \( -nouser -o -nogroup \) -print 2>/dev/null \
    | xargs -r chown root:root
echo "    完成。"

echo "[4/4] 恢复 dpkg 校验位记录（可选，需要网络）"
if ping -c1 -W2 archive.ubuntu.com >/dev/null 2>&1; then
    apt-get update -qq 2>/dev/null
    apt-get install --reinstall -y sudo sudo-rs policykit-1 2>/dev/null \
        && echo "    已重装 sudo / sudo-rs / policykit-1。"
else
    echo "    无网络，跳过（属主已直接修正，不影响使用）。"
fi

echo ""
echo "======== 修复完成，验证： ========"
sudo -v 2>/dev/null && echo "sudo 正常 ✅" || echo "sudo 仍异常，请检查上面输出"
pkexec --version >/dev/null 2>&1 && echo "pkexec 正常 ✅" || echo "pkexec 可能仍需修复"
echo "================================"
echo "小贴士：重新登录一次让用户组生效（id 命令应显示 sudo 组）。"
