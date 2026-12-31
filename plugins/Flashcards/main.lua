local xoj = require("xoj")
local panel = xoj.panels.add{ id = "cards", label = "Flashcards", icon = "view-paged-symbolic" }
local cards, at, open = {}, 1, false
local show

-- How often the card of this text was known. It comes from the file, which may hold anything
local function knownOf(text)
  local ok, data = pcall(function() return text.data end)
  local known = ok and type(data) == "table" and tonumber(data.known) or 0
  if not (known >= 0 and known < 1000000) then return 0 end
  return math.floor(known)
end

-- A text such as "Capital of Peru :: Lima" is a card. How often it was known is kept with the text, in the file
local function collect()
  cards, at, open = {}, 1, false
  for _, e in ipairs(xoj.document.elements{ kind = "text" }) do
    local front, back = e.text:match("^%s*(.-)%s*::%s*(.-)%s*$")
    if front and front ~= "" and back ~= "" then
      cards[#cards + 1] = { front = front, back = back, target = e, known = knownOf(e),
                            place = #cards }
    end
  end
  -- Those which were known less often first, else in the order of the document
  table.sort(cards, function(a, b)
    if a.known ~= b.known then return a.known < b.known end
    return a.place < b.place
  end)
  show()
end

-- `gain` is added to what the text has now, which an undo may have changed. Nothing: the card was not known
local function rate(gain)
  local card = cards[at]
  -- A text which was deleted meanwhile has nothing to keep the number with
  if card.target:exists() then
    local ok, message = pcall(xoj.document.edit, "Rate card", function()
      card.target.data = { known = gain and knownOf(card.target) + gain or 0 }
    end)
    if not ok then xoj.toast("The rating could not be kept: " .. tostring(message)) end
  end
  at, open = at + 1, false
  show()
end

function show()
  local card = cards[at]
  if not card then
    panel:setContent{
      { kind = "label", size = "xl", bold = true, text = #cards > 0 and "Done for today" or "No cards yet" },
      { kind = "label", style = "dimmed", text = "Write a text such as\nCapital of Peru :: Lima" },
      { kind = "button", id = "again", label = "Start again", style = "primary", run = collect },
    }
    return
  end
  local content = {
    { kind = "progress", id = "progress", label = "Card " .. at .. " of " .. #cards, value = (at - 1) / #cards },
    { kind = "label", id = "front", size = open and "md" or "xl", bold = not open, style = open and "dimmed" or nil,
      text = card.front },
  }
  if open then
    content[3] = { kind = "label", id = "back", size = "xl", bold = true, text = card.back }
    content[4] = { kind = "row",
      { kind = "button", id = "bad", label = "Again", key = "1", run = function() rate() end },
      { kind = "button", id = "good", label = "Good", key = "2", run = function() rate(1) end },
      { kind = "button", id = "easy", label = "Easy", key = "3", run = function() rate(3) end } }
  else
    content[3] = { kind = "button", id = "open", label = "Show answer", style = "primary", key = "space",
                   run = function() open = true show() panel:focus("good") end }
  end
  panel:setContent(content)
end

xoj.events.on("documentReplaced", collect)
collect()
