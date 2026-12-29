#include "hardwarereport.h"
#include <QTextLayout>
#include <QtMath>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QGuiApplication>
#include <QPainter>
#include <QPdfWriter>
#include <QProcess>
#include <QSaveFile>
#include <QScreen>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QThread>
#include <QtConcurrent/QtConcurrentRun>

namespace {
void add(QVariantList &rows, const QString &name, const QString &body) {
    const auto text = body.trimmed();
    rows << QVariantMap{{"name", name}, {"body", text.isEmpty() ? HardwareReport::tr("Unavailable") : text}};
}

QString query(const QString &program, const QStringList &args) {
    QProcess p;
    p.start(program, args);
    if (!p.waitForStarted(3000))
        return {};
    if (!p.waitForFinished(20000)) {
        p.kill();
        p.waitForFinished();
        return HardwareReport::tr("Query timed out");
    }
    if (p.exitStatus() != QProcess::NormalExit || p.exitCode() != 0)
        return {};
    return QString::fromUtf8(p.readAllStandardOutput()).trimmed();
}

#ifdef Q_OS_LINUX
QString readValue(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.read(262144)).trimmed() : QString();
}
QString devices(const QString &dir, const QStringList &keys) {
    QStringList result;
    for (const auto &device : QDir(dir).entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        QStringList values;
        for (const auto &key : keys) {
            const auto v = readValue(dir + "/" + device + "/" + key);
            if (!v.isEmpty()) values << key + " = " + v;
        }
        if (!values.isEmpty()) result << device + "   " + values.join("   ·   ");
    }
    return result.join("\n");
}
#endif

QVariantList collect(QVariantList rows) {
    using R = HardwareReport;
#ifdef Q_OS_MACOS
    const auto profile = [&](const QString &name, QStringList types) {
        add(rows, name, query("/usr/sbin/system_profiler", QStringList{"-detailLevel", "full"} + types));
    };
    profile(R::tr("System and firmware"), {"SPHardwareDataType", "SPSoftwareDataType"});
    profile(R::tr("Processor and memory"), {"SPMemoryDataType"});
    add(rows, "CPU", query("/usr/sbin/sysctl", {"machdep.cpu.brand_string", "hw.physicalcpu", "hw.logicalcpu", "hw.memsize", "hw.cachelinesize"}));
    profile(R::tr("Graphics and audio"), {"SPDisplaysDataType","SPAudioDataType","SPCameraDataType"});
    profile(R::tr("Storage"), {"SPStorageDataType","SPNVMeDataType","SPSerialATADataType"});
    profile("PCI · USB · Thunderbolt", {"SPPCIDataType","SPUSBDataType","SPThunderboltDataType"});
    profile(R::tr("Network"), {"SPNetworkDataType","SPEthernetDataType","SPBluetoothDataType"});
    profile(R::tr("Power"), {"SPPowerDataType"});
    profile(R::tr("Drivers"), {"SPExtensionsDataType"});
#elif defined(Q_OS_WIN)
    const auto cim = [&](const QString &name, const QStringList &classes) {
        QString script = "[Console]::OutputEncoding=[Text.Encoding]::UTF8; ";
        for (const auto &c : classes)
            script += "Get-CimInstance Win32_" + c + " -ErrorAction SilentlyContinue | Format-List * | Out-String -Width 300; ";
        add(rows, name, query(QDir::fromNativeSeparators(qEnvironmentVariable("SystemRoot"))
            + "/System32/WindowsPowerShell/v1.0/powershell.exe",
            {"-NoProfile", "-NonInteractive", "-Command", script}));
    };
    cim(R::tr("System and firmware"), {"OperatingSystem","ComputerSystem","BIOS","BaseBoard","SystemEnclosure"});
    cim(R::tr("Processor and memory"), {"Processor","CacheMemory","PhysicalMemory","PhysicalMemoryArray"});
    cim(R::tr("Graphics and audio"), {"VideoController","DesktopMonitor","SoundDevice"});
    cim(R::tr("Storage"), {"DiskDrive","DiskPartition","LogicalDisk","SCSIController"});
    cim("USB", {"USBController","USBHub"});
    cim(R::tr("Network"), {"NetworkAdapter","NetworkAdapterConfiguration"});
    cim(R::tr("Power"), {"Battery","TemperatureProbe","Fan"});
    add(rows, R::tr("Drivers"), query(qEnvironmentVariable("SystemRoot") + "/System32/WindowsPowerShell/v1.0/powershell.exe",
        {"-NoProfile","-NonInteractive","-Command","[Console]::OutputEncoding=[Text.Encoding]::UTF8; Get-CimInstance Win32_PnPSignedDriver | Select-Object DeviceName,Manufacturer,DriverVersion,DriverDate,InfName,IsSigned | Format-List | Out-String -Width 300"}));
#elif defined(Q_OS_LINUX)
    add(rows, R::tr("System and firmware"), readValue("/etc/os-release") + "\n" +
        devices("/sys/class/dmi", {"sys_vendor","product_name","product_version","board_vendor","board_name","bios_vendor","bios_version","bios_date"}));
    auto cpu = query("/usr/bin/lscpu", {});
    if (cpu.isEmpty()) cpu = readValue("/proc/cpuinfo").section("\n\n",0,0);
    add(rows, R::tr("Processor and memory"), cpu + "\n\n" + readValue("/proc/meminfo"));
    add(rows, R::tr("Graphics and audio"), devices("/sys/class/drm", {"status","modes","device/vendor","device/device"}) + "\n" + readValue("/proc/asound/cards"));
    add(rows, R::tr("Storage"), query("/usr/bin/lsblk", {"-o","NAME,MODEL,VENDOR,SERIAL,SIZE,TYPE,FSTYPE,FSVER,TRAN,ROTA,RO,MOUNTPOINTS"}));
    auto pci = query("/usr/bin/lspci", {"-nnk"});
    add(rows, "PCI", pci.isEmpty() ? devices("/sys/bus/pci/devices", {"class","vendor","device","revision"}) : pci);
    add(rows, "USB", devices("/sys/bus/usb/devices", {"manufacturer","product","idVendor","idProduct","speed","serial"}));
    add(rows, R::tr("Network"), devices("/sys/class/net", {"address","operstate","speed","mtu"}) + "\n" + query("/usr/bin/ip", {"-br","address"}));
    add(rows, R::tr("Power"), devices("/sys/class/power_supply", {"uevent"}));
    QStringList readings;
    for (const auto &id : QDir("/sys/class/hwmon").entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        const QString dir = "/sys/class/hwmon/" + id + "/";
        for (const auto &file : QDir(dir).entryList({"temp*_input","fan*_input","in*_input","power*_input"}, QDir::Files)) {
            const auto key = file.section('_',0,0);
            const auto unit = key.startsWith("temp") ? " m°C" : key.startsWith("fan") ? " RPM" : key.startsWith("power") ? " µW" : " mV";
            const auto raw = readValue(dir + file);
            if (!raw.isEmpty()) readings << readValue(dir+"name")+" · "+key+" "+readValue(dir+key+"_label")+" = "+raw+unit;
        }
    }
    add(rows, R::tr("Sensors"), readings.join("\n"));
    add(rows, R::tr("Drivers"), readValue("/proc/modules"));
#endif
    QStringList volumes;
    for (const auto &v : QStorageInfo::mountedVolumes())
        if (v.isValid() && v.isReady())
            volumes << QString("%1   %2   %3 / %4 GiB").arg(v.rootPath(), QString::fromUtf8(v.fileSystemType()))
                .arg(v.bytesAvailable()/1073741824.,0,'f',2).arg(v.bytesTotal()/1073741824.,0,'f',2);
    add(rows, R::tr("Volumes · available / total"), volumes.join("\n"));
    return rows;
}
}

HardwareReport::HardwareReport(FilePicker *p) : picker(p) {
    connect(picker, &FilePicker::picked, this, [this](const QString &purpose, const QUrl &url) {
        if (!purpose.startsWith("hardware.") || !url.isLocalFile()) return;
        const auto format = purpose.section('.',1);
        auto path = url.toLocalFile();
        if (!path.endsWith("." + format, Qt::CaseInsensitive)) {
            path += "." + format;
            if (QFileInfo::exists(path)) {
                message = tr("File already exists");
                emit changed();
                return;
            }
        }
        message = writeReport(path, format, rows) ? tr("Saved to %1").arg(path) : tr("Could not save report");
        emit changed();
    });
}

void HardwareReport::scan() {
    if (running) return;
    running = true;
    message.clear();
    emit changed();
    QVariantList summary;
    QStringList lines{QSysInfo::prettyProductName(), QSysInfo::kernelType()+" "+QSysInfo::kernelVersion(),
        QSysInfo::currentCpuArchitecture()+" · "+QString::number(QThread::idealThreadCount())+" threads",
        QSysInfo::machineHostName(), QDateTime::currentDateTime().toString(Qt::ISODate)};
    for (const auto *s : QGuiApplication::screens())
        lines << QString("%1 %2 · %3 × %4 · %5 Hz · %6×").arg(s->manufacturer(),s->name())
            .arg(s->size().width()).arg(s->size().height()).arg(s->refreshRate()).arg(s->devicePixelRatio());
    add(summary, tr("Overview"), lines.join("\n"));
    auto *watch = new QFutureWatcher<QVariantList>(this);
    connect(watch, &QFutureWatcherBase::finished, this, [this,watch] {
        rows = watch->result();
        running = false;
        watch->deleteLater();
        emit changed();
    });
    watch->setFuture(QtConcurrent::run(collect, summary));
}

void HardwareReport::save(const QString &format) {
    if (running || rows.isEmpty() || !QStringList{"htm","txt","pdf","md"}.contains(format)) return;
    FilePicker::Request r;
    r.purpose = "hardware." + format;
    r.title = tr("Export report");
    r.save = true;
    r.patterns = {"*." + format};
    r.suggestedName = "GCP-Hardware-" + QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss.") + format;
    r.startFolder = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    picker->pick(r);
}

bool HardwareReport::writeReport(const QString &path, const QString &format, const QVariantList &sections) {
    if (sections.isEmpty() || !QStringList{"htm","txt","pdf","md"}.contains(format)) return false;
    QSaveFile out(path);
    if (!out.open(QIODevice::WriteOnly)) return false;
    const QString title = "GCP-USB-TOOLS   /   Hardware";
    const QString credit = "Bruno Albertini | Gestão Cultural Pro";
    if (format == "pdf") {
        QPdfWriter pdf(&out);
        pdf.setTitle(title);
        pdf.setCreator(credit);
        pdf.setResolution(144);
        pdf.setPageSize(QPageSize(QPageSize::A4));
        QPainter pen(&pdf);
        if (!pen.isActive()) return false;
        int y = 0, page = 0;
        const int w = pdf.width(), h = pdf.height();
        auto header = [&] {
            if (page && !pdf.newPage()) return false;
            pen.fillRect(0,0,w,92,QColor("#10243e"));
            pen.fillRect(0,88,w,4,QColor("#10b8ad"));
            pen.setPen(Qt::white);
            pen.setFont(QFont("Helvetica",14,QFont::Bold));
            pen.drawText(26,55,title);
            pen.setFont(QFont("Helvetica",9));
            pen.setPen(QColor("#51647c"));
            pen.drawText(15,h-12,credit);
            pen.drawText(w-74,h-12,QString::number(++page));
            y = 112;
            return true;
        };
        if (!header()) return false;
        for (const auto &entry : sections) {
            const auto row = entry.toMap();
            auto heading = [&] {
                pen.fillRect(0,y,w,48,QColor("#e6f2fa"));
                pen.setPen(QColor("#035c88"));
                pen.setFont(QFont("Helvetica",11,QFont::Bold));
                pen.drawText(16,y+32,row["name"].toString());
                y += 58;
                pen.setFont(QFont("Courier",8));
                pen.setPen(QColor("#182b45"));
            };
            if (y > h-150 && !header()) return false;
            heading();
            for (const auto &line : row["body"].toString().split('\n')) {
                QTextLayout layout(line,pen.font(),&pdf);
                QTextOption option;
                option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
                layout.setTextOption(option);
                layout.beginLayout();
                for (;;) {
                    auto part = layout.createLine();
                    if (!part.isValid()) break;
                    part.setLineWidth(w-36);
                    if (y + part.height() > h-54) {
                        if (!header()) return false;
                        heading();
                    }
                    part.draw(&pen,QPointF(16,y));
                    y += qCeil(part.height())+2;
                }
                layout.endLayout();
            }
            y += 20;
        }
        if (!pen.end()) return false;
    } else {
        const bool html = format == "htm", md = format == "md";
        QString doc = html ? "<!doctype html><meta charset=utf-8><meta name=viewport content='width=device-width,initial-scale=1'><title>GCP Hardware</title>"
            "<style>body{margin:4% auto;padding:0 4%;max-width:1080px;background:#f1f6fa;color:#132e48;font:16px system-ui}header,section{padding:1.4rem;border-radius:14px;margin-bottom:18px;background:white}header{background:#10243e;color:white;border-bottom:5px solid #10b8ad}h2{color:#056285;font-size:1.15rem;break-after:avoid}pre{white-space:pre-wrap;overflow-wrap:anywhere;line-height:1.55}a{color:#046990}nav{padding:12px;line-height:2}</style><header><h1>"+title+"</h1>"+credit+"</header><nav>"
            : (md ? "# " : "") + title + "\n" + credit + "\n\n";
        if (html) {
            for (int i=0;i<sections.size();++i)
                doc += "<a href='#s"+QString::number(i)+"'>"+sections[i].toMap()["name"].toString().toHtmlEscaped()+"</a> &nbsp; ";
            doc += "</nav>";
        }
        int i=0;
        for (const auto &entry : sections) {
            const auto row = entry.toMap();
            const auto name = row["name"].toString(), body = row["body"].toString();
            if (html) doc += "<section id='s"+QString::number(i++)+"'><h2>"+name.toHtmlEscaped()+"</h2><pre>"+body.toHtmlEscaped()+"</pre></section>";
            else if (md) doc += "## "+name+"\n\n    "+QString(body).replace("\n","\n    ")+"\n\n";
            else doc += name+"\n"+QString(58,'-')+"\n"+body+"\n\n";
        }
        const auto bytes = doc.toUtf8();
        if (out.write(bytes) != bytes.size()) return false;
    }
    return out.commit();
}
