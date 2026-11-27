#!/bin/sh
# 安装并启动 systemd 服务
# 用法: sudo ./install_service.sh [安装目录，默认 /opt/faceidentification]
set -e

INSTALL_DIR="${1:-/opt/faceidentification}"
SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
SERVICE_SRC="${SCRIPT_DIR}/faceidentification.service"
SERVICE_DST="/etc/systemd/system/faceidentification.service"

if [ ! -x "${INSTALL_DIR}/bin/faceidentification" ]; then
    echo "未找到 ${INSTALL_DIR}/bin/faceidentification，请先部署程序"
    exit 1
fi

sed "s|@INSTALL_DIR@|${INSTALL_DIR}|g" "${SERVICE_SRC}" > "${SERVICE_DST}"
chmod 644 "${SERVICE_DST}"

systemctl daemon-reload
systemctl enable faceidentification
systemctl restart faceidentification

echo "服务已安装并启动。查看状态: systemctl status faceidentification"
echo "查看日志: journalctl -u faceidentification -f"