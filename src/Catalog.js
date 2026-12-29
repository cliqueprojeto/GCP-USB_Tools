// URLs are built in. Remote metadata can supply version text only.
function items(family) {
    if (family === "macOS")
        return ["Golden Gate", "Tahoe", "Sequoia", "Sonoma", "Ventura", "Monterey", "Big Sur"].map(
            (name, i) => ({name: "macOS " + name, cycle: ["27","26","15","14","13","12","11"][i],
                           source: "macos", url: "https://support.apple.com/102662"}))
    if (family === "Windows")
        return ["11", "10"].map(v => ({name: "Windows " + v, source: "windows", cycle: v,
            url: "https://www.microsoft.com/software-download/windows" + v}))
    return [
        {name:"Ubuntu LTS", source:"ubuntu", lts:true, url:"https://ubuntu.com/download/desktop"},
        {name:"Ubuntu", source:"ubuntu", url:"https://releases.ubuntu.com/"},
        {name:"Debian", source:"debian", url:"https://www.debian.org/distrib/"},
        {name:"Linux Mint", source:"linuxmint", url:"https://linuxmint.com/download.php"},
        {name:"BigLinux", url:"https://www.biglinux.com.br/"},
        {name:"Manjaro", url:"https://manjaro.org/products/download/x86"},
        {name:"Arch Linux", source:"arch", url:"https://archlinux.org/download/"},
        {name:"Omarchy", source:"omarchy", url:"https://omarchy.org/"},
        {name:"Zorin OS", url:"https://zorin.com/os/download/"},
        {name:"Fedora Workstation", source:"fedora", url:"https://fedoraproject.org/workstation/download/"},
        {name:"Deepin", url:"https://www.deepin.org/en/download/"},
        {name:"elementary OS", url:"https://elementary.io/"},
        {name:"openSUSE", url:"https://get.opensuse.org/"},
        {name:"Pop!_OS", url:"https://system76.com/pop/"}
    ]
}

function endpoint(source) {
    if (source === "arch") return "https://archlinux.org/releases/json/"
    if (source === "omarchy") return "https://api.github.com/repos/basecamp/omarchy/releases/latest"
    return "https://endoflife.date/api/v1/products/" + source + "/"
}

function version(item, data) {
    if (!data) return ""
    let value = ""
    if (item.source === "arch") value = data.latest_version
    else if (item.source === "omarchy") value = data.tag_name
    else {
        const rows = data.result && data.result.releases
        if (!Array.isArray(rows)) return ""
        for (const row of rows) {
            if (!row || !row.releaseDate || Date.parse(row.releaseDate) > Date.now()) continue
            const cycle = String(row.name)
            if (item.source === "windows") {
                const match = cycle.match(/^(10|11)-(\d{2}h[12])(?:-|$)/i)
                if (!match || match[1] !== item.cycle) continue
                return match[2].toUpperCase()
            }
            if (item.cycle && item.cycle !== cycle) continue
            if (item.lts && !row.isLts) continue
            value = row.latest && row.latest.name || cycle
            break
        }
    }
    return /^v?[0-9]+([.][0-9]+){0,4}$/.test(String(value)) ? String(value) : ""
}

// Keep compatibility with older installers, and include newly released names.
function macItems(data) {
    const entries = items("macOS")
    const rows = data && data.result && data.result.releases
    if (!Array.isArray(rows)) return entries
    for (const row of rows) {
        if (!row || !/^\d{2}$/.test(row.name) || Number(row.name) <= 27 ||
                !(Date.parse(row.releaseDate) <= Date.now()) || entries.some(i => i.cycle === row.name)) continue
        const name = /^[A-Za-z ]{2,35}$/.test(row.codename || "") ? row.codename : row.name
        entries.push({name:"macOS " + name, source:"macos", cycle:String(row.name), url:entries[0].url})
    }
    return entries.sort((a,b) => Number(b.cycle) - Number(a.cycle))
}
