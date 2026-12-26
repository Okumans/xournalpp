-- Example plugin, used by the tests: the label of its command is the number of words in the text boxes.
local count = 0

local function label()
    return count == 1 and "1 word" or count .. " words"
end

local command = xoj.commands.add{ id = "count", label = label(), toolbar = true,
                                  run = function() xoj.toast(label()) end }

xoj.events.on("pagesEdited", function()
    count = 0
    for _, text in ipairs(app.getTexts("all")) do
        for _ in text.text:gmatch("%S+") do
            count = count + 1
        end
    end
    command:setLabel(label())
end)
