const positions = new Map()
function loadPositions(saved) {
    for (const [file, position] of Object.entries(saved)) positions.set(file, position.map(Number))
}
function snapshot() {
    savePosition()
    return Object.fromEntries(positions)
}
let currentFile = ""
function forgetPosition(path) {
    positions.delete(path)
    if (currentFile === path) currentFile = ""
}
function savePosition() {
    if (!currentFile) return
    if (!scrollY) { positions.delete(currentFile); return }
    const blocks = document.body.children
    let i = 0, end = blocks.length
    while (end - i > 1) {
        const mid = (i + end) >> 1
        if (blocks[mid].offsetTop <= scrollY) i = mid
        else end = mid
    }
    positions.set(currentFile, [i, scrollY - (blocks[i]?.offsetTop || 0), scrollY])
}
function restorePosition() {
    const pos = positions.get(currentFile)
    if (!pos) return scrollTo(0, 0)
    const block = document.body.children[pos[0]]
    scrollTo(0, block ? block.offsetTop + pos[1] : pos[2])
}

// Keep the same character throughout a resize, even when it wraps into the middle of a line.
let topLine
function trackLine(line) {
    topLine = {...line, scroll: scrollY, width: innerWidth, height: innerHeight}
}
function rememberLine() {
    if (topLine?.scroll === scrollY) return
    // A toolbar update can see the new viewport and clamped scrollY before resize fires.
    if (topLine && (topLine.width !== innerWidth || topLine.height !== innerHeight)) return
    topLine = null
    const root = document.documentElement
    if (root.style.minHeight && (!scrollY || scrollY + innerHeight <= document.body.offsetHeight))
        root.style.minHeight = ""
    if (!currentFile || !scrollY) return
    const style = getComputedStyle(document.body)
    const x = parseFloat(style.paddingLeft) + 1
    const step = parseFloat(style.lineHeight)
    for (let y = step / 2; y < innerHeight; y += step) {
        const range = document.caretRangeFromPoint(x, y)
        if (!range) continue
        const node = range.startContainer
        if (node.nodeType !== Node.TEXT_NODE) continue
        if (range.startOffset < node.length) range.setEnd(node, range.startOffset + 1)
        const rect = range.getBoundingClientRect()
        if (rect.bottom <= 0) continue
        trackLine({range, top: rect.top})
        break
    }
}
function restoreLine() {
    if (!topLine) return
    if (topLine.chapter !== undefined) return jumpToChapter(topLine.chapter)
    const y = Math.round(scrollY + topLine.range.getBoundingClientRect().top - topLine.top)
    // Leave room below the last passage when the window grows.
    const height = y + innerHeight
    document.documentElement.style.minHeight = height > document.body.offsetHeight ? height + "px" : ""
    scrollTo(0, y)
    trackLine(topLine)
}
addEventListener("scroll", rememberLine)
addEventListener("resize", restoreLine)

function addCopyButton(code) {
    const button = document.createElement("button")
    button.className = "copy"
    button.ariaLabel = "Copy code"
    button.innerHTML = '<svg viewBox="0 0 24 24" aria-hidden="true"><path d="M8 8h13v13H8zM16 5V3H3v13h2"/><path d="M4 12l5 5L20 6"/></svg>'
    button.onclick = async () => {
        await navigator.clipboard.writeText(code.textContent)
        button.classList.add("copied")
        setTimeout(() => button.classList.remove("copied"), 1200)
    }
    code.after(button)
}
let revision, pieces, first, last, headings, visibleRuns
function jumpToChapter(index) {
    document.documentElement.style.minHeight = ""
    headings[index]?.scrollIntoView()
    // Keep the heading below the floating toolbar until the reader scrolls again.
    trackLine({chapter: index})
}
function currentChapter() {
    if (!headings?.length) return -1
    if (topLine?.scroll === scrollY && topLine.chapter !== undefined) return topLine.chapter
    if (scrollY > 0 && scrollY + innerHeight >= document.documentElement.scrollHeight - 1)
        return headings.length - 1
    const line = parseFloat(getComputedStyle(headings[0]).scrollMarginTop)
        + parseFloat(getComputedStyle(document.body).lineHeight)
    let lo = 0, hi = headings.length
    while (lo < hi) {
        const mid = (lo + hi) >> 1
        if (headings[mid].getBoundingClientRect().top <= line) lo = mid + 1
        else hi = mid
    }
    if (!lo && headings[0] === document.body.firstElementChild) return 0
    return lo - 1
}
function render(path, html, style, page) {
    revision = page
    CSS.highlights.clear()
    visibleRuns = null
    first = last = 0
    savePosition()
    currentFile = path
    document.body.classList.toggle("source", !/\.(md|markdown|mdx|mdown|mkd)$/i.test(path))
    document.body.innerHTML = html
    document.querySelectorAll("body:not(.source) pre > code").forEach(addCopyButton)
    headings = document.querySelectorAll("h1,h2,h3,h4,h5,h6")
    pieces = document.querySelectorAll("code[data-lazy] > span")
    applyStyle(...style)
    restorePosition()
    topLine = null
    rememberLine()
    return {
        lazy: pieces.length > 0,
        chapters: Array.from(headings, h => ({level: Number(h.tagName[1]), title: h.textContent.trim()}))
    }
}
function stylePage(path, style) {
    // A tab switch can update the zoom while the previous document is still visible.
    if (path !== currentFile) return
    rememberLine()
    applyStyle(...style)
    restoreLine()
}
function applyStyle(colors, light, vscode, size, textFont, codeFont, topInset) {
    const root = document.documentElement
    // A previous theme may have supplied additional syntax colors.
    root.style.cssText = ""
    for (const [name,color] of Object.entries(colors)) root.style.setProperty("--" + name, color)
    const changed = root.classList.contains("vscode") !== vscode
    root.classList.toggle("vscode", vscode)
    if (changed && visibleRuns) paintCode(...visibleRuns)
    root.style.colorScheme = light ? "light" : "dark"
    root.classList.toggle("light", light)
    root.style.fontSize = size + "px"
    root.style.setProperty("--top-inset", topInset + "px")
    document.body.style.fontFamily = textFont ? JSON.stringify(textFont) + ", system-ui, sans-serif" : ""
    root.style.setProperty("--code-font", codeFont ? JSON.stringify(codeFont) : "")
}

// Inline chunks preserve wrapping and cross-boundary Find matches, even in minified files.
function visibleCode(page) {
    if (revision !== page || !pieces.length) return ""
    let lo = 0, hi = pieces.length
    while (lo < hi) {
        const mid = (lo + hi) >> 1
        if (pieces[mid].getBoundingClientRect().bottom < -innerHeight) lo = mid + 1
        else hi = mid
    }
    while (hi < pieces.length && pieces[hi].getBoundingClientRect().top < 2 * innerHeight) ++hi
    if (first === lo && last === hi) return ""
    visibleRuns = null
    first = lo
    last = hi
    const blocks = [], sections = []
    for (let i = first; i < last;) {
        const code = pieces[i].parentNode
        if (code.start === undefined) {
            code.start = i - Array.prototype.indexOf.call(code.children, pieces[i])
            blocks.push([code.start, code.dataset.lazy, code.textContent])
        }
        const end = Math.min(last, code.start + code.childElementCount)
        sections.push([code.start, i - code.start, end - code.start])
        i = end
    }
    if (!sections.length) CSS.highlights.clear()
    return JSON.stringify({page, window: [first, last], blocks, sections})
}

function paintCode(page, lo, hi, runs) {
    if (revision !== page || first !== lo || last !== hi) return
    visibleRuns = [page, lo, hi, runs]
    const vscode = document.documentElement.classList.contains("vscode")
    const groups = new Map()
    for (const [index, tokens] of runs.entries()) {
        const node = pieces[lo + index].firstChild
        for (let i = 0; i < tokens.length; i += 3) {
            const name = tokens[i].split(" ").at(vscode ? -1 : 0)
            if (!groups.has(name)) groups.set(name, new Highlight())
            groups.get(name).add(new StaticRange({
                startContainer: node, startOffset: tokens[i + 1],
                endContainer: node, endOffset: tokens[i + 2]
            }))
        }
    }
    CSS.highlights.clear()
    for (const [name, group] of groups) CSS.highlights.set(name, group)
}
