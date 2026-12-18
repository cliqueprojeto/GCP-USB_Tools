#pragma once

#include <QString>
#include <QVariantMap>

// Reads this computer's hardware the way a Hackintosh guide asks you to look
// it up: the processor, the graphics, Wi-Fi, Ethernet, Bluetooth, the audio
// codec, and whether it's a laptop or a desktop. Everything comes from /sys,
// /proc and lspci, so no administrator rights are needed. Run it on the
// machine you want to check — this one, or another you boot this app on.
namespace HwScan {

// cpu: {vendor intel|amd|other, family, model, modelHex "0x8E", name, cores}
// gpus/wifi/ethernet: [{vendor "1002", device "164c", id "1002:164c", name, discrete}]
// bluetooth: [{vendor, device, id, name}] (USB)
// audio: [{codec "ALC257", vendor "10ec", id "10ec0257"}]
// machine: {type laptop|desktop, product, board, vendor, bios}
QVariantMap scan();

// Parses one `lspci -D -nn -mm` line into {slot, class, vendor, device, name}.
QVariantMap parseLspciLine(const QString &line);
}
