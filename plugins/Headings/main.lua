local xoj = require("xoj")
local HEADING_SIZE = 18
local found = {}  -- the rows of each page, by the id of the page

local panel = xoj.panels.add{
  id = "headings", label = "Headings", icon = "view-list-symbolic",
  empty = "Texts in size 18 or larger are listed here",
}

local function read(page)
  local rows = {}
  for _, e in ipairs(page:elements{ kind = "text" }) do
    if e.font.size >= HEADING_SIZE then
      rows[#rows + 1] = { id = e.id, label = e.text, target = e, data = e.y }
    end
  end
  table.sort(rows, function(a, b) return a.data < b.data end)
  found[page.id] = rows
end

local function show()
  local all = {}
  for _, page in ipairs(xoj.document.pages()) do
    for _, row in ipairs(found[page.id] or {}) do
      row.suffix = page.number
      all[#all + 1] = row
    end
  end
  panel:setRows(all)
end

xoj.events.on("documentReplaced", function() found = {} end)
xoj.events.on("pageListChanged", show)
xoj.events.on("pagesEdited", function(change)
  for _, p in ipairs(change.pages) do read(xoj.document.page(p.page)) end
  show()
end)

-- Switched on while a document is open
for _, page in ipairs(xoj.document.pages()) do read(page) end
show()
