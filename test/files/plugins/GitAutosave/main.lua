-- Example plugin, used by the tests: when the document is saved inside a git repository, it is committed.

--- Runs git in the folder, and calls `done` if it ends with one of the exit codes; otherwise a toast says why not
local function git(folder, arguments, done, alsoGood)
    local argv = { "git", table.unpack(arguments) }
    local started, problem = pcall(xoj.process.run, {
        argv = argv,
        cwd = folder,
        onDone = function(result)
            if result.code == 0 or (alsoGood and result.code == alsoGood) then
                done(result.code)
                return
            end
            local output = result.stderr ~= "" and result.stderr or result.stdout
            xoj.toast("git " .. arguments[1] .. " failed: " .. (output:match("[^\r\n]+") or "no message"))
        end,
    })
    if not started then
        xoj.toast(problem)
    end
end

xoj.events.on("saved", function()
    local folder, name = app.getDocumentStructure().xoppFilename:match("^(.*)[/\\]([^/\\]+)$")
    if not name then
        return
    end
    git(folder, { "add", "--", name }, function()
        -- With exit code 1 there is a difference to commit
        git(folder, { "diff", "--cached", "--quiet", "--", name }, function(code)
            if code == 1 then
                git(folder, { "commit", "--quiet", "--message", "Save " .. name, "--", name }, function() end)
            end
        end, 1)
    end)
end)
