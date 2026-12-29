const assert = require("node:assert/strict")
const vm = require("node:vm")
const api = {}
vm.runInNewContext(require("node:fs").readFileSync("src/Catalog.js","utf8"), api)
const row = (name,version) => ({ name, latest:{name:version}, releaseDate:"2024-01-01" })
const data = (...releases) => ({result:{releases}})
const linux = api.items("Linux")
assert(linux.length >= 12)
assert.equal(api.version(linux[0],data(row("25","25.1"),{...row("24","24.04.4"),isLts:true})), "24.04.4")
assert.equal(api.version(linux[1],data(row("25","<script>"))), "")
assert.equal(api.version(api.items("Windows")[0],data(row("11-25h2-e","10.0"))), "25H2")
const mac = api.macItems(data(row("28","28.0")))
assert.equal(mac[0].cycle,"28")
assert.equal(api.version(mac.find(i=>i.cycle==="26"),data(row("26","26.1"))),"26.1")
assert.equal(api.version(linux[0],null),"")
for (const item of [...linux,...mac,...api.items("Windows")]) assert(item.url.startsWith("https://"))
if (process.argv.includes("--live")) (async () => {
    const checked = new Set()
    for (const item of [...linux,...api.items("macOS"),...api.items("Windows")]) {
        if (!item.source || checked.has(item.source)) continue
        checked.add(item.source)
        let version = ""
        try {
            const response = await fetch(api.endpoint(item.source),{signal:AbortSignal.timeout(8000)})
            if (response.ok) version = api.version(item,await response.json())
        } catch {}
        console.log("::notice::"+item.name+" · "+(version || "site oficial"))
    }
})()
