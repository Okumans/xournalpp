---@meta
app = {}
--- *
--- Activate the action, triggering callbacks. Actions with state from an enum
--- (like ToolType, ToolSize, EraserSize, OrderChange) should be accessed via the app.C
--- table of constants for consistency between different versions of Xournal++
--- @param action Action
--- @param state nil | any
--- 
--- Example 1: app.activateAction("arrange-selection-order", app.C.OrderChange.bringForward)
--- Example 2: app.activateAction("setsquare")
--- Example 3: app.activateAction("tool-fill")
function app.activateAction(action, state) end

--- Adds images from the provided paths or the provided image data on the current page on the current layer.
--- 
--- @param opts {images:{path:string, data:string, x:number, y:number, maxHeight:number, maxWidth:number,
--- aspectRatio:boolean}[], allowUndoRedoAction:string}
--- @return lightuserdata|string[]
--- 
--- Global parameters:
---  - images table: array of image-parameter-tables
---  - allowUndoRedoAction string: Decides how the change gets introduced into the undoRedo action list "individual",
---    "grouped" or "none"
--- 
--- Parameters per image:
---  - path string: filepath to the image
---    or
--- - data string: (file) content of the image (exactly one of path and data should be specified)
---  - x number: x-Coordinate where to place the left upper corner of the image (default: 0)
---  - y number: y-Coordinate where to place the left upper corner of the image (default: 0)
---  scaling options:
---  - maxWidth integer: sets the width of the image in pixels. If that is too large for the page the image gets scaled
---    down keeping the aspect-ratio provided by maxWidth/maxHeight (default: -1)
---  - maxHeight integer: sets the height of the image in pixels. If that is too large for the page the image gets scaled
---    down keeping the aspect-ratio provided by maxWidth/maxHeight (default: -1)
---  - aspectRatio boolean: should the image be scaled in the other dimension to preserve the aspect ratio? Is only set
---    to false if the parameter is false, nil leads to the default value of true (default: true)
---  - scale number: factor to apply to the both dimensions in the end after setting width/height (with/without
---    keeping aspect ratio) (default: 1)
--- 
--- Note about scaling:
--- If the maxHeight-, the maxWidth- as well as the aspectRatio-parameter are given, the image will fit into the
--- rectangle specified with maxHeight/maxWidth. To preserve the aspect ratio, one dimension will be smaller than
--- specified. Still, the scale parameter is applied after this width/height scaling and if after that the dimensions are
--- too large for the page, the image still gets scaled down afterwards.
--- 
--- Returns a table with as many values as images were passed. A value of type lightuserdata represents the reference to
--- the image, while on error the value corresponding to the image will be a string with the error message. If the
--- parameters don't fit at all, a real lua error might be thrown immediately.
--- 
--- Example 1: local refs = app.addImages{images={{path="/media/data/myImg.png", x=10, y=20, scale=2},
---                                            {path="/media/data/myImg2.png", maxHeight=300, aspectRatio=true}},
---                                    allowUndoRedoAction="grouped",
---                                            }
--- Example 2: local refs = app.addImages{images={{data="<binary image data>", x=100, y=200, maxHeight=300,
--- maxWidth=400}}}
function app.addImages(opts) end

--- Adds url links as specified to the current layer.
--- 
--- Global parameters:
---   - links table: array of link-parameter-tables
---   - allowUndoRedoAction string: Decides how the change gets introduced into the undoRedo action list "individual",
--- "grouped" or "none"
--- 
--- @param opts {links:{text:string, url:string, alignment:integer|nil, font:{name:string, size:number}, color:integer,
--- x:number, y:number}[], allowUndoRedoAction:string}
--- @return lightuserdata[] references to the created link elements
--- 
--- Parameters per link:
---   - text string: displayed text (required)
---   - url string: url this link refers to (required)
---   - alignment integer: text alignment, use app.C.Alignment_* (default: app.C.Alignment_left = 0)
---   - font table {name string, size number} (default: currently configured font/size from the settings)
---   - color integer: RGB hex code for the text-color (default: color of text tool)
---   - x number: x-position of the box (upper left corner) (required)
---   - y number: y-position of the box (upper left corner) (required)
--- 
--- Example:
--- 
--- local refs = app.addLinks{links={
---   {
---     text="Xournal++ Website",
---     url="https://xournalpp.github.io",
---     alignment=app.C.Alignment_left,
---     font={name="Noto Sans Mono Medium", size=8.0},
---     color=0x1259b9,
---     x = 50.0,
---     y = 50.0,
---   },
---   {
---     text="email address",
---     url="mailto:admin@example.com",
---     alignment=app.C.Alignment_center,
---     font={name="Noto Sans Mono Medium", size=8.0},
---     color=0x0,
---     x = 150.0,
---     y = 50.0,
---   },
--- }
function app.addLinks(opts) end

--- Given a table containing a series of splines, draws a batch of strokes on the canvas.
--- Expects a table of tables containing eight coordinate pairs, along with attributes of the stroke.
--- 
--- @param opts {splines:{coordinates:number[], tool:string, width:number, color:integer, fill:number,
--- linestyle:string}[], allowUndoRedoAction:string}
--- @return lightuserdata[] references to the created strokes
--- 
--- Required Arguments: splines
--- Optional Arguments: pressure, tool, width, color, fill, lineStyle
--- 
--- If optional arguments are not provided, the specified tool settings are used.
--- If the tool is not provided, the current pen settings are used.
--- The only tools supported are Pen and Highlighter.
--- 
--- The function expects 8 points per spline segment. Due to the nature of cubic
--- splines, you must pass your points in a repeating pattern:
--- startX, startY, ctrl1X, ctrl1Y, ctrl2X, ctrl2Y, endX, endY, startX, startY, ...
--- 
--- The function checks that the length of the coordinate table is divisible by eight, and will throw
--- an error if it is not.
--- 
--- Example: local refs = app.addSplines({
---            ["splines"] = { -- The outer table is a table of strokes
---                ["coordinates"] = { -- Each inner table is a coord stream that represents SplineSegments that can be
--- assembled into a stroke
---                  [1] = 880.0, // Every eight coordinates (4 pairs) is a SplineSegment
---                  [2] = 874.0,
---                  [3] = 881.3295,
---                  [4] = 851.5736,
---                  [5] = 877.2915,
---                  [6] = 828.2946,
---                  [7] = 875.1697,
---                  [8] = 806.0,
---                  ... -- A spline can be made up of as many SplineSegments as is necessary.
---                },
---                -- Tool options are also specified per-stroke
---                ["width"] = 1.4,
---                ["color"] = 0xff0000,
---                ["fill"] = 0,
---                ["tool"] = "pen",
---                ["lineStyle"] = "plain"
---            },
---            ["allowUndoRedoAction"] = "grouped", -- Each batch of splines can be grouped into one undo/redo action (or
--- "individual" or "none")
---        })
function app.addSplines(opts) end

--- Given a table of sets of points, draws a batch of strokes on the canvas.
--- Expects three tables of equal length: one for X, one for Y, and one for
--- stroke pressure, along with attributes of the stroke. Each stroke has
--- attributes handled individually.
--- 
--- @param opts {strokes:{X:number[], Y:number[], pressure:number[], tool:string, width:number, color:integer,
--- fill:number, linestyle:string}[], allowUndoRedoAction:string}
--- @return lightuserdata[] references to the created strokes
--- 
--- Required Arguments: X, Y
--- Optional Arguments: pressure, tool, width, color, fill, lineStyle
--- 
--- If optional arguments are not provided, the specified tool settings are used.
--- If the tool is not provided, the current pen settings are used.
--- The only tools supported are Pen and Highlighter.
--- 
--- The function checks for consistency among table lengths, and throws an
--- error if there is a discrepancy
--- 
--- Example:
--- 
--- local refs = app.addStrokes({
---     ["strokes"] = { -- The outer table is a table of strokes
---         {   -- Inside a stroke are three tables of equivalent length that represent a series of points
---             ["x"]        = { [1] = 110.0, [2] = 120.0, [3] = 130.0, ... },
---             ["y"]        = { [1] = 200.0, [2] = 205.0, [3] = 210.0, ... },
---             ["pressure"] = { [1] = 0.8,   [2] = 0.9,   [3] = 1.1, ... },
---             -- Each stroke has individually handled options
---             ["tool"] = "pen",
---             ["width"] = 3.8,
---             ["color"] = 0xa000f0,
---             ["fill"] = 0,
---             ["lineStyle"] = "solid",
---         },
---         {
---             ["x"]        = { [1] = 310.0, [2] = 320.0, [3] = 330.0, ... },
---             ["y"]        = { [1] = 300.0, [2] = 305.0, [3] = 310.0, ... },
---             ["pressure"] = { [1] = 3.0,   [2] = 3.0,   [3] = 3.0, ... },
---             ["tool"] = "pen",
---             ["width"] = 1.21,
---             ["color"] = 0x808000,
---             ["fill"] = 0,
---             ["lineStyle"] = "solid",
---         },
---         {
---             ["x"]        = { [1] = 27.0,  [2] = 28.0,  [3] = 30.0, ... },
---             ["y"]        = { [1] = 100.0, [2] = 102.3, [3] = 102.5, ... },
---             ["pressure"] = { [1] = 1.0,   [2] = 1.0,   [3] = 1.0, ... },
---             ["tool"] = "pen",
---             ["width"] = 1.0,
---             ["color"] = 0x00aaaa,
---             ["fill"] = 0,
---             ["lineStyle"] = "dashdot",
---         },
---     },
---     ["allowUndoRedoAction"] = "grouped", -- Each batch of strokes can be grouped into one undo/redo action (or
--- "individual" or "none")
--- })
function app.addStrokes(opts) end

--- Adds textboxes as specified to the current layer.
--- 
--- Global parameters:
---   - texts table: array of text-parameter-tables
---   - allowUndoRedoAction string: Decides how the change gets introduced into the undoRedo action list "individual",
--- "grouped" or "none"
--- 
--- @param opts {texts:{text:string, font:{name:string, size:number}, color:integer, x:number, y:number,
--- wrap:number|nil}[], allowUndoRedoAction:string}
--- @return lightuserdata[] references to the created text elements
--- 
--- Parameters per textbox:
---   - text string: content of the textbox (required)
---   - font table {name string, size number} (default: currently configured font/size from the settings)
---   - color integer: RGB hex code for the text-color (default: color of text tool)
---   - x number: x-position of the box (upper left corner) (required)
---   - y number: y-position of the box (upper left corner) (required)
---   - wrap number|nil: width of the wrap (default: no wrap)
--- 
--- Example:
--- 
--- local refs = app.addTexts{texts={
---   {
---     text="Hello World",
---     font={name="Noto Sans Mono Medium", size=8.0},
---     color=0x1259b9,
---     x = 50.0,
---     y = 50.0,
---   },
---   {
---     text="Testing some long text that may need wrapping",
---     font={name="Noto Sans Mono Medium", size=8.0},
---     color=0x0,
---     x = 150.0,
---     y = 50.0,
---     wrap = 200.0,
---   },
--- }
function app.addTexts(opts) end

--- Adds those elements from the current layer to the current selection,
--- whose addresses are in refs. If there is no selection create one.
--- 
--- @param refs lightuserdata[] references to elements from the current layer
--- 
--- Required argument: refs
--- 
--- Example: local refs = app.addStrokes( <some stroke data> )
---          app.addToSelection(refs)
--- 
function app.addToSelection(refs) end

--- *
--- Change the action's state, triggering callbacks. Actions with state from an enum
--- (like ToolType, ToolSize, EraserSize, OrderChange) should be accessed via the app.C
--- table of constants for consistency between different versions of Xournal++
--- @param action Action
--- @param state any
--- 
--- Example 1: app.changeActionState("select-tool",  app.C.Tool_text)
--- Example 2: app.changeActionState("set-layout-vertical", false)
--- Example 3: app.changeActionState("set-columns-or-rows", -3)      # 3 rows
--- Example 4: app.changeActionState("tool-color", 0xff0000)         # red color
--- Example 5: app.changeActionState("zoom", 2.25)
--- Example 6: app.changeActionState("tool-pen-line-style", "cust: 1 5 3 5")
function app.changeActionState(action, state) end

--- Select Background Pdf Page for Current Page
--- First argument is an integer (page number) and the second argument is a boolean (isRelative)
--- specifying whether the page number is relative to the current pdf page or absolute
--- 
--- @param pageNr integer page-nunmber
--- @param relative boolean should `pageNr` be interpreted relative?
--- 
--- Example 1: app.changeBackgroundPdfPageNr(1, true)
--- changes the pdf page to the next one (relative mode)
--- 
--- Example 2: app.changeBackgroundPdfPageNr(7, false)
--- changes the page background to the 7th pdf page (absolute mode)
function app.changeBackgroundPdfPageNr(pageNr, relative) end

--- Change page background of current page
--- 
--- @param background string backgroundType (e.g. "graph")
--- 
--- Example: app.changeCurrentPageBackground("graph")
--- changes the page background of the current page to graph paper
function app.changeCurrentPageBackground(background) end

--- Change color of a specified tool or of the current tool
--- 
--- @param opts {color: integer, tool: string, selection: boolean} options (`selection=true` -> new color applies to
--- active selection as well, `tool=nil` (unset) -> currently active tool is being used)
--- 
--- Example 1: app.changeToolColor({["color"] = 0xff00ff, ["tool"] = "PEN"})
--- changes the color of the pen tool to violet without applying this change to the current selection
--- 
--- Example 2: app.changeToolColor({["color"] = 0xff0000, ["selection"] = true })
--- changes the color of the current tool to red and also applies it to the current selection if there is one
function app.changeToolColor(opts) end

--- Clears a selection by releasing its elements to the current layer.
--- 
--- Example: app.clearSelection()
--- 
function app.clearSelection() end

--- Deletes the pages with these numbers, whatever is selected in the sidebar, as one undo step. The action
--- "delete-page" deletes the selected pages instead. The current page stays current if it is not deleted.
--- 
--- @param pageNrs integer[] the numbers of the pages, the first page being number 1
--- 
--- Example: app.deletePages({2, 3})
function app.deletePages(pageNrs) end

--- Exports the current document as a pdf or as a svg or png image
--- 
--- The extension of outputFile (.pdf, .svg or .png, in any case) picks the format, any other is an error.
--- 
--- @param opts {outputFile:string, range:string, background:string, progressiveMode: boolean, backend: string}
--- 
--- Example 1:
--- app.export({["outputFile"] = "Test.pdf", ["range"] = "2-5; 7", ["background"] = "none", ["progressiveMode"] = true})
--- uses progressiveMode, so for each page of the document, instead of rendering one PDF page, the page layers are
--- rendered one by one to produce as many pages as there are layers.
--- 
--- Example 2:
--- app.export({["outputFile"] = "Test.svg", ["range"] = "3-", ["background"] = "unruled"})
--- 
--- Example 3:
--- app.export({["outputFile"] = "Test.png", ["layerRange"] = "1-2", ["background"] = "all", ["pngWidth"] = 800})
--- 
--- Example 4:
--- app.export({["outputFile"] = "Test.pdf", ["backend"] = "cairo"})
--- uses the cairo backend for the PDF export, which has a proper support for cropped pages.
function app.export(opts) end

--- Create an 'Open File' dialog and when the user has chosen a filepath
--- call a callback function whose sole argument is the filepath.
--- 
--- @param cb string name of the callback function(path:string) to call when a file was chosen
--- @param types string[] array of the different allowed extensions e.g. {'\*.bmp', '\*.png'}
--- 
--- Examples:
---   app.fileDialogOpen("cb", {})
---   app.fileDialogOpen("cb", {'*.bmp', '*.png'})
function app.fileDialogOpen(cb, types) end

--- Create a 'Save As' dialog and once the user has chosen the filepath of the location to save
--- calls the specified callback function to which it passes the filepath or the empty string, if the
--- operation was cancelled.
--- 
--- @param cb string name of the callback function(path:string) to call when a file has been chosen
--- @param filename string suggestion for a filename, defaults to "Untitled"
--- 
--- Examples:
---   app.fileDialogSave("cb") -- defaults to suggestion "Untitled" in current working directory
---   app.fileDialogSave("cb", "foo") -- suggests "foo" as filename in current working directory
---   app.fileDialogSave("cb", "/path/to/folder/bar.png") -- suggestes the given absolute path
function app.fileDialogSave(cb, filename) end

--- *
--- Get the action's state. For actions with state from an enum
--- (like ToolType, ToolSize, EraserSize, OrderChange) the return value should
--- be compared to the app.C table of constants for consistency between different
--- versions of Xournal++
--- @param action Action
--- 
--- Example 1: if app.getActionState("select-tool") == app.C.Tool_text then
---               print("Currently the text tool is selected")
---            end
--- Example 2: app.getActionState("set-layout-vertical")    -- whether the layout is vertical or not
--- Example 3: app.getActionState("set-columns-or-rows")    -- number of columns (positive values) or rows (negative
--- values) Example 4: app.getActionState("tool-color")             -- current color Example 5:
--- app.getActionState("zoom")                   -- current zoom value Example 6:
--- app.getActionState("tool-pen-line-style")    -- current pen line style (as a string)
function app.getActionState(action) end

--- Query all colors of the current palette.
--- 
--- @return {color: integer, name: string}[] options
--- 
--- Example: palette = app.getColorPalette()
--- possible return value:
--- {
---     [1] = {color = 0xffffff, name = "white" },
---     [2] = {color = 0x000000, name = "black" },
---     [3] = {color = 0xdc8a78, name = "Rosewater" },
--- }
--- 
function app.getColorPalette() end

--- Gets the display DPI.
--- 
--- @return integer displayDpi dpi of the display
--- 
--- Example: app.getDisplayDpi()
function app.getDisplayDpi() end

--- Returns a table encoding the document structure in a Lua table.
--- 
--- @return {pages:{pageWidth:number, pageHeight:number, isAnnotated:boolean, pageTypeFormat:string,
--- pageTypeConfig:string, backgroundColor:integer, pdfBackgroundPageNo:integer, layers:{isVisible:boolean,
--- isAnnotated:boolean}[], currentLayer:integer}[], currentPage:integer, pdfBackgroundFilename:string,
--- xoppFilename:string}
--- 
--- The shape of the returned Lua table will be:
--- {
---   "pages" = {
---     {
---       "pageWidth" = number,
---       "pageHeight" = number,
---       "isAnnotated" = bool,
---       "pageTypeFormat" = string,
---       "pageTypeConfig" = string,
---       "backgroundColor" = integer,
---       "pdfBackgroundPageNo" = integer (0, if there is no pdf background page),
---       "layers" = {
---         [0] = {
---           "isVisible" = bool
---         },
---         [1] = {
---           "isVisible" = bool,
---           "isAnnotated" = bool
---         },
---         ...
---       },
---       "currentLayer" = integer
---     },
---     ...
---   }
---   "currentPage" = integer,
---   "pdfBackgroundFilename" = string (empty if there is none)
---   "xoppFilename" = string (empty if there is none)
--- }
--- 
--- Example: local docStructure = app.getDocumentStructure()
function app.getDocumentStructure() end

--- Counts the elements of every kind, also of those which no other function returns (formulas, shapes)
--- 
--- Required argument: type ("selection" or "layer" or "page" or "all")
--- 
--- Example: local n = app.getElementCount("layer")
function app.getElementCount() end

--- Get the plugin's folder for writing one of
--- - config files
--- - data files
--- - state files
--- and forces it to exist.
--- 
--- @param type string "config", "data" or "state"
--- @return string file path
--- 
--- Example 1: local configFolder = app.getFolder("config")
--- 
--- Example 2: local stateFolder = app.getFolder("state")
--- 
function app.getFolder(type) end

--- Get the current font for text tool
--- 
--- @return table: A table with 'name' and 'size' fields representing the current font
--- 
--- Example:
---   local font = app.getFont()
---   print(font.name)  -- "Arial"
---   print(font.size)  -- 12
function app.getFont() end

--- Get list of available font families on the system
--- 
--- @return table: A table containing:
---                - families: array of font family names
---                - current: index of the currently selected font (or nil if not found)
--- 
--- Example:
---   local fonts = app.getFonts()
---   for i, family in ipairs(fonts.families) do
---       print(i, family)
---   end
---   print("Current font index:", fonts.current)
function app.getFonts() end

--- Puts a Lua Table of the Images (from the selection tool / selected layer / selected page / all document) onto the
--- stack. When called with "page" to retrieve all elements on the current page, it also adds a field "layer" for
--- the layer containing the element, and when called with "all" it additionally adds a field "page" containing its page
--- index together with its layer (all of them being indexed from 1).
--- 
--- Is inverse to app.addImages
--- 
--- @param type string "selection" or "layer" or "page" or "all"
--- @return {x:number, y:number, width:number, height:number, data:string, format:string, imageWidth:number,
--- imageHeight:number, ref:lightuserdata, page:number|nil, layer:number|nil}[] images
--- 
--- Required argument: type ("selection" or "layer" or "page" or "all")
--- 
--- Example: local images = app.getImages("selection")
--- 
--- return value:
--- {
---     {
---         ["x"] = number,
---         ["y"] = number,
---         ["width"] = number,    (width when inserted into Xournal++)
---         ["height"] = number,   (height when inserted into Xournal++)
---         ["data"] = string,
---         ["format"] = string,
---         ["imageWidth"] = integer,
---         ["imageHeight"] = integer,
---         ["ref"] = userdata: 0x5f644c0700d0
---         ["page"] = 1, -- Only present when called with "all"
---         ["layer"] = 1, -- Only present when called with "all" or "page"
---     },
---     {
---         ...
---     },
---     ...
--- }
function app.getImages(type) end

--- Returns a list of lua table of the url links (from current selection / current layer / current page / all pages).
--- When called with "page" to retrieve all elements on the current page, it also adds a field "layer" for the
--- layer containing the element, and when called with "all" it additionally adds a field "page" containing its page
--- index together with its layer (all of them being indexed from 1).
--- 
--- Is mostly inverse to app.addLinks (except getLinks may also retrieve the width/height/page/layer of the link box)
--- 
--- @param type string "selection" or "layer" or "page" or "all"
--- @return {text:string, url:string, alignment:integer, font:{name:string, size:number}, color:integer, x:number,
--- y:number, width:number, height:number, ref:lightuserdata, page:number|nil, layer:number|nil}[] links
--- 
--- Required argument: type ("selection" or "layer" or "page" or "all")
--- 
--- Example: local links = app.getLinks("all")
--- 
--- possible return value:
--- {
---   {
---     text = "Xournal++ Website",
---     url  = "https://xournalpp.github.io",
---     alignment = 0,  -- app.C.Alignment_left
---     font = {
---             name = "Noto Sans Mono Medium",
---             size = 8.0,
---            },
---     color = 0x1259b9,
---     x = 50.0,
---     y = 50.0,
---     width = 89.0,
---     height = 16.0,
---     ref = userdata: 0x5f644c0700d0
---     page = 1, -- Only present when called with the "all" argument
---     layer = 1, -- Only present when called with the "all" or "page" argument
---   },
---   {
---     text = "email address",
---     url  = "mailto:admin@example.com",
---     alignment = 1 -- app.C.Alignment_center
---     font = {
---             name = "Noto Sans Mono Medium",
---             size = 8.0,
---            },
---     color = 0x0,
---     x = 150.0,
---     y = 50.0,
---     width = 69.0,
---     height = 16.0,
---     ref = userdata: 0x5f644c0701e8
---     page = 2,
---     layer = 1,
---   },
--- }
--- 
function app.getLinks(type) end

--- Obtains the label of the specified page in the pdf background.
--- 
--- @param page integer
--- @return string|nil Returns the label on success and (nil, message) if page number is out of range.
--- @return string
--- 
--- Example 1: local label = app.getPageLabel(10)
---  ' obtains the page label of page 10 in the background pdf
function app.getPageLabel(page) end

--- Obtains the current absolute scroll position (position on the whole layout) and width and height of the currently
--- visible window, measured in pixels.
--- 
--- @return {x:number, y:number, width:number, height:number}
--- 
--- Example: local scrollPos = app.getScrollPos()
--- 
--- return value:
--- {
---     ["x"] = number,
---     ["y"] = number,
---     ["width"] = number,
---     ["height"] = number,
--- }
function app.getScrollPos() end

--- Puts a Lua Table of the Strokes (from the selection tool / selected layer / selected page / all document) onto the
--- stack. When called with "page" to retrieve all elements on the current page, it also adds a field "layer" for
--- the layer containing the element, and when called with "all" it additionally adds a field "page" containing its page
--- index together with its layer (all of them being indexed from 1).
--- 
--- Is inverse to app.addStrokes
--- 
--- @param type string "selection" or "layer" or "page" or "all"
--- @return {x:number[], y:number[], pressure:number[], tool:string, width:number, color:integer, fill:number,
--- linestyle:string, ref:lightuserdata, page:number|nil, layer:number|nil}[] strokes
--- 
--- Required argument: type ("selection" or "layer" or "page" or "all")
--- 
--- Example: local strokes = app.getStrokes("all")
--- 
--- possible return value:
--- {
---         {   -- Inside a stroke are three tables of equivalent length that represent a series of points
---             ["x"]        = { [1] = 110.0, [2] = 120.0, [3] = 130.0, ... },
---             ["y"]        = { [1] = 200.0, [2] = 205.0, [3] = 210.0, ... },
---             -- pressure is only present if pressure is set -> pressure member might be nil
---             ["pressure"] = { [1] = 0.8,   [2] = 0.9,   [3] = 1.1, ... },
---             -- Each stroke has individually handled options
---             ["tool"] = "pen",
---             ["width"] = 3.8,
---             ["color"] = 0xa000f0,
---             ["fill"] = 0,
---             ["lineStyle"] = "plain",
---             ["ref"] = userdata: 0x5f644c02c538,
---             ["page"] = 1, -- Only present when called with "all"
---             ["layer"] = 1, -- Only present when called with "all" or "page"
---         },
---         {
---             ["x"]         = {207, 207.5, 315.2, 315.29, 207.5844},
---             ["y"]         = {108, 167.4, 167.4, 108.70, 108.7094},
---             ["tool"]      = "pen",
---             ["width"]     = 0.85,
---             ["color"]     = 16744448,
---             ["fill"]      = -1,
---             ["lineStyle"] = "plain",
---             ["ref"] = userdata: 0x5f644c02d440
---             ["page"] = 2,
---             ["layer"] = 1,
---         },
---         {
---             ["x"]         = {387.60, 387.6042, 500.879, 500.87, 387.604},
---             ["y"]         = {153.14, 215.8661, 215.866, 153.14, 153.148},
---             ["tool"]      = "pen",
---             ["width"]     = 0.85,
---             ["color"]     = 16744448,
---             ["fill"]      = -1,
---             ["lineStyle"] = "plain",
---             ["ref"] = userdata: 0x5f644c0700d0
---             ["page"] = 2,
---             ["layer"] = 2,
---         },
--- }
function app.getStrokes(type) end

--- Returns a list of lua table of the texts (from current selection / current layer / current page / all pages).
--- When called with "page" to retrieve all elements on the current page, it also adds a field "layer" for the
--- layer containing the element, and when called with "all" it additionally adds a field "page" containing its page
--- index together with its layer (all of them being indexed from 1).
--- 
--- Is mostly inverse to app.addTexts (except getTexts may also retrieve the width/height/page/layer of the textbox)
--- 
--- @param type string "selection" or "layer" or "page" or "all"
--- @return {text:string, font:{name:string, size:number}, color:integer, x:number, y:number, wrap:number|nil,
--- width:number, height:number, ref:lightuserdata, page:number|nil, layer:number|nil}[] texts
--- 
--- Required argument: type ("selection" or "layer" or "page" or "all")
--- 
--- Example: local texts = app.getTexts("all")
--- 
--- possible return value:
--- {
---   {
---     text = "Hello World",
---     font = {
---             name = "Noto Sans Mono Medium",
---             size = 8.0,
---            },
---     color = 0x1259b9,
---     x = 127.0,
---     y = 70.0,
---     width = 55.0,
---     height = 23.0,
---     ref = userdata: 0x5f644c0700d0
---     page = 1, -- Only present when called with the "all" argument
---     layer = 1, -- Only present when called with the "all" or "page" argument
---   },
---   {
---     text = "Testing some long text that may need wrapping",
---     font = {
---             name = "Noto Sans Mono Medium",
---             size = 8.0,
---            },
---     color = 0x0,
---     x = 150.0,
---     y = 70.0,
---     wrap = 200.0,
---     width = 55.0,
---     height = 23.0,
---     ref = userdata: 0x5f644c0701e8
---     page = 2,
---     layer = 1,
---   },
--- }
--- 
function app.getTexts(type) end

--- Returns a table encoding all info on the chosen tool (active, pen, highlighter, eraser or text) in a Lua table.
--- 
--- @param tool string tool to get the information for
--- @return {} info varies a lot depending on the tool
--- 
--- The Lua table will be of one of the following shapes
--- 
--- for pen:
--- {
---   "size" = {
---     name = string.
---     value = number
---   }
---   "color" = integer
---   "filled" = bool
---   "fillOpacity" = integer (0 to 255)
---   "drawingType" = string
---   "lineStyle" = string
--- }
--- 
--- See /src/control/ToolEnums.cpp for possible values of "size.name".
--- 
--- for text:
--- {
---   "font" = {
---     name = string.
---     size = number
---   }
---   "color" = integer
--- }
--- 
--- for active tool:
--- {
---   "type" = string
---   "size" = {
---     name = string.
---     value = number
---   }
---   "color" = integer
---   "fillOpacity" = integer (0 to 255)
---   "drawingType" = string
---   "lineStyle" = string
--- }
--- 
--- See /src/control/ToolEnums.cpp for possible values of "type", "size.name", "drawingType" and "lineStyle".
--- 
--- for eraser:
--- {
---   "type" = string
---   "size" = {
---     name = string.
---     value = number
---   }
--- }
--- 
--- See /src/control/ToolEnums.cpp for possible values of "type" and "size.name".
--- 
--- for highlighter:
--- {
---   "size" = {
---     name = string.
---     value = number
---   }
---   "color" = integer
---   "filled" = bool
---   "fillOpacity" = integer (0 to 255)
---   "drawingType" = string
--- }
--- 
--- See /src/control/ToolEnums.cpp for possible values of "size.name".
--- 
--- for selection:
--- {
---   -- bounding box as drawn in the UI (includes padding on all sides)
---   "boundingBox" = {
---      "width"  = number
---      "height" = number
---      "x"      = number
---      "y"      = number
---   }
---   -- same as "boundingBox" but the state before any transformation was applied
---   "originalBounds" = {
---      "width"  = number
---      "height" = number
---      "x"      = number
---      "y"      = number
---   }
---   -- bounds used for snapping (doesn't include padding and doesn't account to line width)
---   -- for more information see https://github.com/xournalpp/xournalpp/pull/4359#issuecomment-1304395011
---   "snappedBounds" = {
---      "width"  = number
---      "height" = number
---      "x"      = number
---      "y"      = number
---   }
---   "rotation" = number
--- }
--- 
--- Example 1: local penInfo = app.getToolInfo("pen")
---            local sizeName = penInfo["size"]["name"]
---            local opacity = penInfo["fillOpacity"]
--- *
--- Example 2: local font = app.getToolInfo("text")["font"]
---            local fontname = font["name"]
---            local fontsize = font["size"]
--- 
--- Example 3: local color = app.getToolInfo("text")["color"]
---            local red = color >> 16 & 0xff
---            local green = color >> 8 & 0xff
---            local blue = color & 0xff
--- 
--- Example 4: local activeToolInfo = app.getToolInfo("active")
---            local thickness = activeToolInfo["size"]["value"]
---            local drawingType = activeToolInfo["drawingType"]
--- 
--- Example 5: local eraserInfo = app.getToolInfo("eraser")
---            local type = eraserInfo["type"]
---            local size = eraserInfo["size"]
---            local sizeName = size["name"]
---            local thickness = size["value"]
--- 
--- Example 6: local highlighterInfo = app.getToolInfo("highlighter")
---            local sizeName = highlighterInfo["size"]["name"]
---            local opacity = highlighterInfo["fillOpacity"]
--- 
--- Example 7: local selectionInfo = app.getToolInfo("selection")
---            local rotation = selectionInfo["rotation"]
---            local boundingX = selectionInfo["boundingBox"]["x"]
---            local snappedBoundsWidth = selectionInfo["snappedBounds"]["width"]
function app.getToolInfo(tool) end

--- Gets the current zoom.
--- 
--- @return double current zoom level
--- 
--- Example: app.getZoom()
function app.getZoom() end

--- Renames file 'from' to file 'to' in the file system.
--- Overwrites 'to' if it already exists.
--- 
--- @param from string
--- @param to string
--- @return number|nil Returns 1 on success, and (nil, message) on failure.
--- @return string
--- 
--- Example:
---   assert(app.glib_rename("path/to/foo", "other/bar"))
--- 
--- Preferred to os.rename() because it works across
--- partitions. Uses glib's rename function.
--- 
--- Returns 1 on success, and (nil, message) on failure.
function app.glib_rename(from, to) end

--- Open a dialog with arbitrary text and buttons (with callbacks)
--- 
--- @param message string
--- @param options table<integer, string> integer to button texts
--- @param cb string name of the callback function(button:integer) to call on user interaction
--- @param error boolean is this message an error (optional)
--- 
--- Example 1: app.openDialog("Test123", {[1] = "Yes", [2] = "No"}, "cb", false)
---   or       app.openDialog("Test123", {"Yes", "No"}, "cb")
--- Pops up a message box with two buttons "Yes" and "No" and executed function "cb" whose single parameter is the number
--- corresponding to the button the user clicked.
--- 
--- If the optional boolean parameter is true, the dialog is treated as an error message
--- Example 2: app.openDialog("Invalid parameter", {"Ok"}, "", true)
--- 
--- Warning: the callback function is never called if the dialog is closed without pressing one of the custom buttons.
function app.openDialog(message, options, cb, error) end

--- Opens a file and by default asks the user what to do with the old document.
--- Returns false if the file could not be opened. While the user still has to answer a question, the outcome is not
--- known yet and true is returned.
--- 
--- @param path string
--- @param pageNr integer scroll to this page (defaults to 1)
--- @param oldDocument boolean don't ask weather to save the old document? (defaults to false)
--- @return boolean success
--- 
--- Example 1: local success = app.openFile("home/username/bg.pdf")
---            asks what to do with the old document and loads the file afterwards, scrolls to top
--- 
--- Example 2: local sucess = app.openFile("home/username/paintings.xopp", 3, true)
---            opens the file, scrolls to the 3rd page and does not ask to save the old document
function app.openFile(path, pageNr, oldDocument) end

--- Notifies program of any updates to the working document caused
--- by the API.
--- 
--- Example: app.refreshPage()
function app.refreshPage() end

--- Registers a new placeholder label for the toolbar.
--- 
--- @param id string: The placeholder ID (must be unique for each placeholder)
--- @param description string: The label description shown in the toolbar
--- 
--- Example:
---   app.registerPlaceholder("vi-mode", "Current mode")
--- 
--- The placeholder can then be updated with app.setPlaceholderValue(id, value).
function app.registerPlaceholder(id, description) end

--- Allow to register menupoints and toolbar buttons. This needs to be called from initUi
--- 
--- @param opts {menu: string, callback: string, toolbarID: string, mode:integer, accelerator:string, shortcut:string,
--- parentPath:string}
---   options (`mode`, `toolbarID`, `accelerator`, `shortcut` and `parentPath` are optional)
--- @return {menuId:integer}
--- 
--- Example 1: app.registerUi({["menu"] = "HelloWorld", callback="printMessage", mode=1, accelerator="<Control>a"})
--- registers a menupoint with name "HelloWorld" executing a function named "printMessage", in mode 1,
--- which can be triggered via the "<Control>a" keyboard accelerator
--- 
--- Example 2: app.registerUi({callback ="blueDashedPen", toolbarId="CUSTOM_PEN_1", iconName="bluePenIcon"})
--- registers a toolbar icon named "bluePenIcon" executing a function named "blueDashedPen". Its button is at the end of
--- the toolbar. A layout in the toolbar.ini file can give it another place, using the name "Plugin::CUSTOM_PEN_1".
--- The icon can also be an image in the folder of the plugin, with its ending: iconName="bluePenIcon.svg".
--- Note that in toolbar.ini the string "Plugin::" must always be prepended to the toolbarId specified in the plugin
--- 
--- Example 3: app.registerUi({menu="Document", callback="newDoc", parentPath="File/New"})
--- registers a menu item "Document" under a submenu "File/New" in the Plugins menu.
--- Use "/" to create nested submenus, e.g., parentPath="File/Export/PDF" creates File > Export > PDF hierarchy.
--- 
--- The mode and accelerator are optional. When specifying the mode, the callback function should have one parameter
---    that receives the mode. This is useful for callback functions that are shared among multiple menu entries.
--- 
--- The optional shortcut is a canvas-scoped key binding. It is dispatched after the active page/input handler gets
--- first chance to consume the key and is suppressed while a text editor is active. Unlike accelerator, it does not
--- install a window-wide GTK accelerator, so it is safe for one-letter tool shortcuts.
--- 
--- The parentPath parameter creates submenu hierarchy. Without it, the menu item appears directly in the Plugins menu.
--- With parentPath, the item is placed under a nested submenu path. For example, parentPath="Tools/Custom"
--- creates "Plugins > [plugin name] > Tools > Custom > [menu item]".
function app.registerUi(opts) end

--- Scrolls to the page specified relatively or absolutely (by default)
--- The page number is clamped to the range between the first and last page.
--- If an action of the user runs the script, the first scroll to another page can be undone with "Back".
--- 
--- @param page integer (automatically clamped)
--- @param relative boolean
--- 
--- Example 1: app.scrollToPage(1, true)
--- scrolls to the next page (relative mode)
--- 
--- Example 2: app.scrollToPage(10)
--- scrolls to page 10 (absolute mode)
function app.scrollToPage(page, relative) end

--- Scrolls to the position relatively (by default) or absolutely (whole layout)
--- 
--- @param x number
--- @param y number
--- @param relative boolean
--- 
--- Example 1: app.scrollToPos(20,10)
--- scrolls 20 pixel right and 10 pixel down from current position (relative mode)
--- 
--- Example 2: app.scrollToPos(200, 50, false)
--- scrolls to absolute pixel coordinates (200, 50) from top left corner of the layout (absolute mode)
function app.scrollToPos(x, y, relative) end

--- Sets background name.
--- 
--- @param name string
--- 
--- Example: app.setBackgroundName("Custom name 1")
--- Changes background name to "Custom name 1"
function app.setBackgroundName(name) end

--- Sets the current layer of the current page as indicated and updates visibility if specified (by default it does not)
--- Displays an error message, if the selected layer does not exist
--- 
--- @param layerNr integer number of the (non-background) layer
--- @param change_visibility boolean true -> makes all layers up to the selected one visible, all others invisible
--- 
--- Example 1: app.setCurrentLayer(2, true)
--- makes the second (non-background) layer the current layer and makes layers 1, 2 and the background layer visible, the
--- others hidden
--- 
--- Example 2: app.setCurrentLayer(2, false)
--- makes the second (non-background) layer the current layer and does not change visibility
function app.setCurrentLayer(layerNr, change_visibility) end

--- Sets currently selected layer's name.
--- 
--- @param name string
--- 
--- Example: app.setCurrentLayerName("Custom name 1")
--- Changes current layer name to "Custom name 1"
function app.setCurrentLayerName(name) end

--- Sets the current page as indicated (without scrolling)
--- The page number passed is clamped to the range between first page and last page
--- 
--- @param pageNr integer (automatically clamped)
--- 
--- Example: app.setCurrentPage(1)
--- makes the first page the new current page
function app.setCurrentPage(pageNr) end

--- Set the current font for text tool
--- 
--- @param font string|table: Either a Pango-style font description string (e.g., "Arial 12")
---                           or a table with 'name' and/or 'size' fields
--- 
--- The font family name is validated against the system's available fonts.
--- If the font is not available, an error is raised.
--- 
--- Examples:
---   app.setFont("Arial 12")
---   app.setFont({name = "Arial", size = 12})
---   app.setFont({name = "Arial"})  -- Only change font name
---   app.setFont({size = 14})       -- Only change font size
function app.setFont(font) end

--- Sets the visibility of the current layer
--- 
--- @param visible boolean
--- 
--- Example: app.setLayerVisibility(true)
--- makes the current layer visible
function app.setLayerVisibility(visible) end

--- Sets the width and height of the current page in pt = 1/72 inch either relatively or absolutely (by default)
--- 
--- @param width number
--- @param height number
--- @param relative boolean
--- 
--- Example 1: app.setPageSize(595.275591, 841.889764)
--- makes the current page have standard (A4 paper) width and height (absolute mode)
--- 
--- Example 2: app.setPageSize(0, 14.17*6, true)
--- adds 14.17*6 pt = 3cm to the height of the page (relative mode)
function app.setPageSize(width, height, relative) end

--- Set the value of a plugin placeholder label in the toolbar.
--- 
--- @param id string: The placeholder ID
--- @param value string: The value to display
--- 
--- Example: app.setPlaceholderValue("vi-mode", "Current mode")
--- Updates the toolbar placeholder with the given value.
function app.setPlaceholderValue(id, value) end

--- Sets the current zoom.
--- 
--- @param zoom number
--- 
--- Example: app.setZoom(2.5)
--- Changes zoom level to 2.5
function app.setZoom(zoom) end

xoj = {}

---The newest version of the plugin interface which this Xournal++ has.
---A plugin says which one it needs with "api=" under [plugin] in its plugin.ini.
---@type integer
xoj.apiVersion = 2

---A command which the plugin has added
---@class Command
---@field id string
local Command = {}

xoj.commands = {}

---A page of the document. Its fields can be set inside of xoj.document.edit
---@class Page
---@field id integer read only. Two handles of the same page are equal by ==; use the id as the key of a table
---@field number integer read only, the first one is 1
---@field width number in points, 1/72 inch
---@field height number in points
---@field background string "plain", "ruled", "lined", "staves", "graph", "dotted", "isodotted", "isograph"; to read only "pdf" and "image"
---@field backgroundColor integer 0xRRGGBB
---@field pdfPage integer|nil read only, the number of the page of the PDF which it shows
---@field layerInUse Layer|nil read only, the one which the user draws on; nil if it is the background
---@field revision integer read only, another one after each change of the page
---@field data any what this plugin keeps on it, saved in the file and copied with it: a table, text, number or boolean, as in xoj.settings.set; nil if there is nothing. Other plugins do not see it. A copy: e.data.x = 1 changes nothing, set it as a whole, or to nil. An error if what is stored is broken
local Page = {}

---A layer of a page. Its fields can only be read, but for data
---@class Layer
---@field id integer see Page
---@field number integer the lowest one is 1
---@field page Page
---@field name string "" if it has none
---@field visible boolean
---@field data any what this plugin keeps on it, saved in the file and copied with it: a table, text, number or boolean, as in xoj.settings.set; nil if there is nothing. Other plugins do not see it. A copy: e.data.x = 1 changes nothing, set it as a whole, or to nil. An error if what is stored is broken
local Layer = {}

---An element on a page. Its fields can be set inside of xoj.document.edit. Which ones there are depends on its kind; the others are nil. false is "none", and xoj.document.MIXED is there when the words of a text differ
---@class Element
---@field id integer read only, see Page
---@field kind string read only: "stroke", "shape", "text", "formula", "image", "link"
---@field page Page read only
---@field layer Layer read only, see Element:moveTo
---@field x number the left side of its box. Setting it moves the element
---@field y number the upper side
---@field width number read only, of its box, without the thickness of its line
---@field height number read only
---@field link string|Page|false where a click on the element leads: an address, a page of this document, or false: nowhere. "#page=5" is the same as the fifth page. That of a text is the one of the whole text, not those of its words. The page may have been deleted since, see Page:exists
---@field image Image|nil the picture of an "image". Setting another one, from xoj.image or of an element, stretches it into the same place
---@field data any what this plugin keeps on it, saved in the file and copied with it: a table, text, number or boolean, as in xoj.settings.set; nil if there is nothing. Other plugins do not see it. A copy: e.data.x = 1 changes nothing, set it as a whole, or to nil. An error if what is stored is broken
---@field color integer|nil of the line, 0xRRGGBB. An opacity is a property of its own
---@field lineWidth number|nil in points
---@field lineStyle string|nil "plain", "dash", "dashdot", "dot", or dashes of your own such as "cust: 6 3"
---@field fill integer|false|nil a color of its own for a shape. false: not filled
---@field fillOpacity number|false|nil above 0, up to 1
---@field opacity number|nil of a shape, above 0, up to 1
---@field corners string|nil of a shape: "sharp", "round"
---@field pathMode string|nil of a line or arrow: "sharp", "curved"
---@field startHead string|nil of a line or arrow: "none", "arrow", "triangle", "dot", ...
---@field endHead string|nil see startHead
---@field tool string|nil read only, what a stroke was drawn with: "pen", "highlighter", "eraser"
---@field shape string|nil read only: "rectangle", "diamond", "ellipse", "line", "arrow"
---@field points {x:number, y:number, width:number|nil}[]|nil a copy: set it as a whole. width: of the line there, for all or none
---@field text string|nil new words have one look
---@field font {name:string, size:number}|nil of the words without one of their own. A copy: set it as a whole
---@field textFont {name:string, size:number}|userdata|nil of all words
---@field fontFamily string|userdata|nil
---@field fontSize number|userdata|nil
---@field bold boolean|userdata|nil
---@field italic boolean|userdata|nil
---@field underline boolean|userdata|nil
---@field strikethrough boolean|userdata|nil
---@field superscript boolean|userdata|nil
---@field subscript boolean|userdata|nil
---@field textColor integer|userdata|nil of the words, also of the label of a shape
---@field textHighlight integer|false|userdata|nil
---@field textHighlightOpacity number|false|userdata|nil false: no word is highlighted
---@field textAlignment string|nil "left", "center", "right"
---@field justify boolean|nil
---@field wrap number|false|nil of a text: how long a line is at most, in points before the text was stretched. false: a line only ends where the text has a line break
local Element = {}

---Reads and changes the open document
xoj.document = {}

---The value of a property for which the words of a text differ. It cannot be set.
---@type userdata
xoj.document.MIXED = nil

---What this plugin keeps in the document, saved in the file: see Element.data. It is known by the id of the
---plugin: give it one with "id=" in plugin.ini. One value may take 64 KB, and all data of a plugin in a
---document 1 MB. Set it inside of xoj.document.edit.
---@type any
xoj.document.data = nil

---A subscription to an event, see xoj.events.on
---@class SettingsGroup
local SettingsGroup = {}

---@class Subscription
local Subscription = {}

xoj.events = {}

---A picture, see xoj.image
---@class Image
---@field width integer in pixels
---@field height integer
---@field bytes string the content of the picture file, as it is
---@field format string|nil "png" or "jpeg"; that of an element can be another one, such as "gif", or nil: not known
local Image = {}

---A tool which the plugin has added, see xoj.tools.add
---@class Tool
---@field id string
local Tool = {}

xoj.tools = {}

---A tab of the plugin in the sidebar, see xoj.panels.add
---@class Panel
---@field id string read only
---@field selected table|nil read only, the marked row: the table which the script gave
local Panel = {}

xoj.panels = {}

---A running timer, see xoj.timer
---@class Timer
local Timer = {}

---A running program, see xoj.process.run
---@class Process
local Process = {}

xoj.process = {}

---Reads and writes JSON
xoj.json = {}

---Stands for null: written as null, and read where a list or the text itself says null.
---@type userdata
xoj.json.NULL = nil

---What the plugin keeps between starts of Xournal++
xoj.settings = {}

---The plugin itself. It may also have a global function onUnload(), which is called before the plugin is
---switched off or loaded again (not when the program ends). It gets little time, and an error in it does
---not stop the unloading.
---Under [plugin] in plugin.ini, "permissions=" lists what the plugin needs as a comma-separated list of:
---"files" (read and write files outside the plugin's folder), "processes" (run other programs), "edit"
---(change the document from an event, timer or process callback) or "everything". An empty value asks for
---none of these; omitting the key counts as "everything".
---Only "everything" gives the debug library, C modules, os.exit, os.setlocale, and an audio recording which
---the user did not ask for.
xoj.plugin = {}

--- Takes the command off the menu, the toolbar and the keys. Its other functions cannot be called after this.
--- 
--- Example: focus:remove()
function Command:remove() end

--- Sets the state of a switch, without running the command.
--- 
--- @param checked boolean
--- 
--- Example: focus:setChecked(true)
function Command:setChecked(checked) end

--- Greys the command out, or makes it available again.
--- 
--- @param enabled boolean
--- 
--- Example: focus:setEnabled(false)
function Command:setEnabled(enabled) end

--- Changes the text of the command in the menu, in the command palette and in the tooltip of its button, unless it has a
--- description.
--- 
--- @param label string
--- 
--- Example: focus:setLabel("Leave focus mode")
function Command:setLabel(label) end

--- Whether the element is in the document, see Page:exists.
--- 
--- @return boolean
--- 
--- Example: if e:exists() then print(e.kind) end
function Element:exists() end

--- Moves the element on its page. Only inside of xoj.document.edit.
--- 
--- @param dx number to the right, in points
--- @param dy number down
--- 
--- Example: e:move(0, 20)
function Element:move(dx, dy) end

--- Takes the element to a layer of any page, or to another place on its own. It stays the same element, and where it was
--- on the page. Only inside of xoj.document.edit.
--- 
--- @param layer Layer
--- @param position integer|nil its place there, 1 is the lowest. Default: on top
--- 
--- Example: e:moveTo(e.layer, 1)
function Element:moveTo(layer, position) end

--- The place of the element on its layer.
--- 
--- @return integer 1 is the lowest
--- 
--- Example: print(e:position())
function Element:position() end

--- All properties which the element has, by their names.
--- 
--- @return table<string, any>
--- 
--- Example: for name, value in pairs(e:properties()) do print(name, value) end
function Element:properties() end

--- Deletes the element. Only inside of xoj.document.edit.
--- 
--- Example: e:remove()
function Element:remove() end

--- Puts other words in the place of some, wherever they are found in a text or in the label of a shape. The new ones
--- look like the first letter which they replace, and all others stay as they are, links too. If no word is left, the
--- text or the label is removed. Only inside of xoj.document.edit.
--- 
--- @param old string as it is written, no pattern
--- @param new string
--- @return integer how often it was found. 0 also for elements which have no words, or whose words cannot be changed
--- 
--- Example: local n = e:replaceText("colour", "color")
function Element:replaceText(old, new) end

--- The elements of the layer, the lowest one first.
--- 
--- @param options {kind:string, hasData:boolean}|nil see xoj.document.elements
--- @return Element[]
--- 
--- Example: print(#layer:elements{ kind = "image" })
function Layer:elements(options) end

--- Whether the layer is in the document, see Page:exists.
--- 
--- @return boolean
--- 
--- Example: if layer:exists() then print(layer.name) end
function Layer:exists() end

--- Makes a new element. Only inside of xoj.document.edit.
--- 
--- Beside the kind the table has the properties of the element. Needed are
---  - for a "stroke": points. `tool` is "pen" (default), "highlighter" or "eraser"
---  - for a "text": text. `x` and `y` are its upper left corner
---  - for a "shape": `shape`, and for "rectangle", "diamond" and "ellipse" x, y, width and height, for "line" and
---    "arrow" points
---  - for an "image": `image`, from xoj.image() or of another element, and x, y, width and height, which it is
---    stretched into
--- Formulas cannot be made in this way. `data` is what the plugin keeps on it, see Element.data, and `link` where a
--- click on it leads, see Element.link.
--- 
--- @param element table
--- @param position integer|nil its place, 1 is the lowest. Default: on top
--- @return Element
--- 
--- Example:
--- layer:insert{ kind = "text", text = "Title", x = 50, y = 50, font = { name = "Sans", size = 24 } }
function Layer:insert(element, position) end

--- Moves the layer on its page. Only inside of xoj.document.edit.
--- 
--- @param number integer the number which it gets, 1 is the lowest
--- 
--- Example: layer:move(1)
function Layer:move(number) end

--- Deletes the layer with its elements. An empty one takes the place of the last one. Only inside of xoj.document.edit.
--- 
--- Example: layer:remove()
function Layer:remove() end

--- The elements of the page, the lowest one first.
--- 
--- @param options {kind:string, hasData:boolean, layer:Layer|integer}|nil see xoj.document.elements; or on this layer
--- @return Element[]
--- 
--- Example: for _, e in ipairs(page:elements{ kind = "stroke", layer = 1 }) do print(e.lineWidth) end
function Page:elements(options) end

--- Whether the page is in the document. It is not after it was deleted or another document was opened, and is again when
--- undo brings it back. All other functions and fields raise an error while it is not.
--- 
--- @return boolean
--- 
--- Example: if page:exists() then print(page.number) end
function Page:exists() end

--- Inserts an empty layer. The one in use stays in use. Only inside of xoj.document.edit.
--- 
--- @param number integer|nil the number which it gets, default: on top of the others
--- @param options {name:string}|nil
--- @return Layer
--- 
--- Example: local layer = page:insertLayer(nil, { name = "Notes" })
function Page:insertLayer(number, options) end

--- The layer with this number.
--- 
--- @param number integer the lowest one is 1
--- @return Layer|nil nil if there is none
--- 
--- Example: local lowest = page:layer(1)
function Page:layer(number) end

--- The layers of the page, the lowest one first.
--- 
--- @return Layer[]
--- 
--- Example: for _, layer in ipairs(page:layers()) do print(layer.name) end
function Page:layers() end

--- Moves the page. Only inside of xoj.document.edit.
--- 
--- @param number integer the number which it gets
--- 
--- Example: page:move(1)
function Page:move(number) end

--- Deletes the page. The last one cannot be deleted. Only inside of xoj.document.edit.
--- 
--- Example: if #page:elements() == 0 then page:remove() end
function Page:remove() end

--- Gives the keyboard to this block, such as a field which the user is to fill in next. Only after an action of the
--- user. The panel has to be seen: else nothing happens.
--- 
--- @param id string the id of a block
--- 
--- Example: panel:focus("formula")
function Panel:focus(id) end

--- Has a drawing area draw again, before the next frame in which it is seen. Many calls before that frame are one
--- drawing. An unknown id, or a block which is no drawing, is an error.
--- 
--- @param id string the id of a block of kind "drawing"
--- 
--- Example: panel:redraw("graph")
function Panel:redraw(id) end

--- Takes the panel away. Calling this again does nothing.
--- 
--- Example: panel:remove()
function Panel:remove() end

--- Marks a row and brings it into sight, as a click does. Nothing is called, and the document stays where it is.
--- With more than one list in the panel this is an error, as is reading `panel.selected`.
--- 
--- @param row string|integer|table|nil the id of the row, or a row, of which only the `id` counts. nil: no row is marked
--- 
--- Example: panel:select(element.id)
function Panel:select(row) end

--- Gives the panel its content: blocks, from top to bottom. It takes the place of what was there, also of a list made
--- with panel:setRows(), which is short for a content of one list.
--- 
--- A block is a table with `kind`. The content is a column too, and takes "gap", "padding" and "align".
--- An unknown option or name is an error, which names the place, and then nothing changes. Blocks with the same `id` and
--- kind as before keep their widget: the marked row and the keyboard stay, and the panel does not scroll. Without an id,
--- kind and place count.
--- 
--- Fields, in which the user types or chooses: "text", "number", "switch", "choice", "color", "font", "file", with the
--- options of xoj.dialog, and label (the name) and id (needed). Also: change = function(value, values), called after
--- the user changed it (a text: a moment after the last key, and before each run); run = function(value, values) for
--- Enter in a text or number; lines = 2 to 10 for a text of several lines (then Shift+Enter is a new line, and Enter
--- too without run); enabled; check. What is typed belongs to the user: it stays when the content is set again, only
--- panel:setValue() goes over it. `default` counts when the field appears for the first time. A text in place of a
--- block, such as "stampWidth", shows the setting of that name of xoj.settings.add and stores it at once.
--- A button with needsValid = true runs only if no field is refused. All functions get `values`, those of all fields.
--- 
--- Kinds, and their options:
---  - label: a text to read. text (needed). size: "xs", "sm", "md" (default), "lg", "xl", "2xl", "3xl"; a large text
---    which does not fit takes the next smaller size. bold. style: "heading", "dimmed", "success", "warning", "error".
---    font: "sans" (default), "serif", "mono", "hand"; a script which a font does not have, such as Thai in "hand" and
---    "mono", is shown in the usual font. color: a hue. background: a hue or "#rrggbb", on which the app picks black or
---    white for the text. padding, by default "md" with a background
---  - button: label and run (needed). needsValid: it first asks all fields. icon: then only the icon is shown, and the
---    label is its name. description: a longer tooltip. style: "primary", "danger". enabled: false greys it. run:
---    function(values), an action of the user. A button without an id whose label changes counts as a new one, which
---    takes no click in the first moment: give an id to a button which is to stay. A held key runs one button or row
--- only
---  - row and column also take background: a hue, which brings a padding of "md"
---  - row: blocks side by side. What does not fit goes into the next line. At most 8, and no list. gap (default "sm"),
---    padding, align: "start", "center", "end", "fill" (default). A row of buttons alone takes the whole width also in
---    a column with another align; its own align places them
---  - column: blocks below each other. gap, padding, align, and grow: it takes the room which is left, and scrolls
---  - space: free room. One above and one below bring a block to the middle
---  - list: id (needed), label (for screen readers), rows as of panel:setRows(), run, toggle, empty
---  - messages: the view of a chat. id (needed), label (for screen readers), empty (a text while there is nothing),
---    items: { id, text (both needed), from: "user" for the user's own, "assistant" or none for others, name, busy,
--- error, markdown }. A message with the id of an earlier one is that message. The last 500 are shown
---  - picture: image from xoj.image() and label (both needed; the label is what a screen reader says). Never larger than
---    it is, as wide as the panel at most, at most 400 pixels high. 50 megapixels for all of a panel, beyond that the
---    label is shown
---  - progress: label (needed) above a bar. value from 0 to 1; without it the bar moves
---  - a button also takes key: a letter, a digit or "space", once in a panel. It presses the button while the keyboard
---    is in the panel and not in a field, and is named in the tooltip
---  - drawing: an area into which the plugin draws, see "Drawings" in docs/plugins/panels.md. id, label (the name for a
---    screen reader) and draw (all needed). height (20 to 2000 pixels) or aspect (width divided by height, 0.1 to 10);
---    without both it takes the room which is left. cursor: "arrow" (default), "crosshair", "pointer", "text", "move" or
---    "none". draw = function(a) returns the items, as a preview of a tool, and what is to be seen as a text. a has
---    width, height (pixels of the interface), font = {name, size}, dark, highContrast, reducedMotion. Items may name
---    colors: "text", "dimmed", "line", "panel" and the hues. draw only reads and draws. Optional input handlers:
---    press(e, g), move(e, g), release(e, g), cancel(g) (move, release and cancel need press), hover(e) (not for touch),
---    zoom(e) (Ctrl+wheel or pinch; plain wheel always scrolls the panel), key(e), keyUp(e) (takes focus by click, Tab
---    or panel:focus; Tab, Escape and Ctrl/Alt/Super stay with the app; keyUp runs once for every key that ran, also on
---    focus/window/block loss) and tick(seconds, a) (runs before each frame while in sight, seconds <= 0.1, shared 1/3
---    time budget across all areas of the window). Events carry width and height; press, move and hover may return cheap
---    items painted over the drawing (no gradients, filled paths <= 100 steps, pictures <= 1 megapixel, <= 3000 steps,
---    <= 50 ms within the 64 MiB limit; skipped and noted once in the log otherwise); g survives setContent; release and
---    key may change the document and call panel:focus; a failing press or move gets no release or cancel
--- 
--- A hue is "gray", "red", "orange", "yellow", "green", "teal", "blue", "purple", "pink" or "accent", the color of the
--- system; the app picks a shade which can be read, in light, dark and high contrast. "style" says how something went;
--- "color" and "background" are for things which are only different. Two options which both set the color of the text
--- are an error.
--- 
--- gap and padding are "none", "xs", "sm", "md", "lg", "xl" or "2xl". Rows and columns may stand in each other, 4 deep.
--- A panel shows 200 blocks at most, a label 10000 letters and a button 200.
--- 
--- @param content table the blocks, and the options of the column
--- 
--- Example:
--- panel:setContent{
---   { kind = "label", style = "heading", text = "Cards" },
---   { kind = "label", size = "2xl", bold = true, text = "Photosynthesis" },
---   { kind = "row",
---     { kind = "button", id = "bad", label = "Again", run = function() end },
---     { kind = "button", id = "good", label = "Good", style = "primary", run = function() end } },
--- }
function Panel:setContent(content) end

--- Gives the panel all its rows. Those it had before are gone. What is on the screen stays where it is, the marked row
--- stays marked, and the keyboard stays on its row, if there is still a row with this `id`.
--- 
--- A row is a table with
---  - id: a text or a whole number, such as element.id. Needed, and each only once
---  - label: text. Needed
---  - description: a second line
---  - suffix: a short text at the end of the row, such as the number of a page
---  - icon: the name of an icon, or an image in the folder of the plugin
---  - checked: true or false: the row has a box
---  - target: a page, a layer or an element. A click on the row goes there, before `run` of the panel is called
---  - data: whatever the script wants to find in `run` and `toggle`
--- 
--- All texts are shown as they are, without markup, in one line. The first 10000 rows are shown.
--- 
--- @param rows table[] in their order
--- 
--- Example: panel:setRows{ { id = 1, label = "First page", target = xoj.document.page(1) } }
function Panel:setRows(rows) end

--- Puts a value into a field, also over what the user typed. Nothing is called. A value which the field cannot have is
--- an error, and so is a call from the "check" of a field.
--- 
--- @param id string
--- @param value any
--- 
--- Example: panel:setValue("formula", "x^2")
function Panel:setValue(id, value) end

--- Opens the sidebar with this panel. Only after an action of the user, such as in `run` of a command.
--- The keyboard goes into the panel if it was not on screen before.
--- 
--- Example: panel:show()
function Panel:show() end

--- What is in this field now. The value of a number is the last one which was taken over, with Enter or by leaving the
--- field. An unknown id is an error.
--- 
--- @param id string the id of a field, which is the name of a setting for a setting
--- @return any as the values of xoj.dialog
--- 
--- Example: local formula = panel:value("formula")
function Panel:value(id) end

--- Kills the program and everything it started. `onDone` is not called after this. Calling it again, or after the
--- program has ended, does nothing.
--- 
--- Example: process:cancel()
function Process:cancel() end

--- Says that nothing more comes: the input is closed once all which was written is in. Most programs finish their work
--- then, and all they still write arrives. Does nothing for a program without keepInput, or one which has ended.
--- 
--- Example: process:closeInput()
function Process:closeInput() end

--- Asks the program and everything it started to end, and kills after 2 seconds what is left (Windows has no way to
--- ask: only the input is closed). What they still write is thrown away, and no more lines are handed on. `onDone` is
--- called, with `stopped = true`, once nothing of them is left and nothing holds the output; also for a program which
--- has ended by then. Calling it again, or after onDone, does nothing. A script which starts a new program at once gets
--- the onDone of the old one later: use cancel() then, or check which program it is.
--- 
--- Example: process:stop()
function Process:stop() end

--- Writes to the input of a program which was started with keepInput = true, after what was written before. It returns
--- at once, also while the program is not reading: true says that the text is accepted, not that the program has read
--- it. Add the line end yourself if the program reads lines. The programs are killed right after onUnload(): what is
--- written there may not arrive any more.
--- 
--- nil, "closed": the program has ended or was stopped or cancelled, has closed its input, or closeInput() was called.
--- That it closed its input may only show at a later call. nil, "full": more than 32 MiB would wait for the program;
--- nothing of this text was taken. One text of more than 32 MiB is an error, and so is a process without keepInput.
--- 
--- @param text string
--- @return boolean|nil, string|nil problem
--- 
--- Example: process:write("2 ^ 100\n")
function Process:write(text) end

--- Takes the settings off the page. The stored values stay. Does nothing if that was done before.
--- 
--- Example: group:remove()
function SettingsGroup:remove() end

--- Ends the subscription. Calling it again does nothing.
--- 
--- Example: sub:remove()
function Subscription:remove() end

--- Ends the timer: its function is not called again. Calling this again does nothing.
--- 
--- Example: timer:remove()
function Timer:remove() end

--- Takes the tool away. A gesture of it which is running ends, and none of its functions is called any more.
--- 
--- Example: dot:remove()
function Tool:remove() end

--- Chooses the tool, as a click on its button does.
--- 
--- Example: dot:select()
function Tool:select() end

--- Adds a command: it appears in the menu of the plugin and in the command palette. This can be called at any time.
--- 
--- @param opts {id:string, label:string, run:function, description:string, icon:string, accelerator:string,
--- canvasKey:string, menuPath:string, contextMenu:string|string[], toolbar:boolean, checked:boolean, enabled:boolean}
---   `id`, `label` and `run` are needed, the others are optional
---  - id: letters, digits, "-", "_" and "."; other commands of the plugin have other ids
---  - run: the function which is called. If the command is a switch, it gets whether the switch is on now
---  - description: the tooltip of the toolbar button (default: the label)
---  - icon: the name of an icon, or an image in the folder of the plugin, such as "icons/focus.svg". The colors of an
---    image whose name ends with "-symbolic.svg" follow the theme.
---  - accelerator: keys which work in the whole window, such as "<Control><Shift>F9"
---  - canvasKey: a key which works while the canvas has the keyboard and no text is written, such as "j"
---  - menuPath: submenus in the menu of the plugin, such as "Tools/Custom"
---  - contextMenu: "pages" or "layers", or both in a table: the command is also in the menu of a page or a layer in the
---    sidebar (right click, or the button "⋮"). There it is for xoj.document.selectedPages(), or for the layer in use of
---    the current page: a right click changes to that layer first.
---  - toolbar: whether there is a button at the end of the toolbar (default: false). A layout in toolbar.ini can give it
---    another place, with the name "Plugin::" and the id of the result.
---  - checked: if it is given, the command is a switch, and this is its state
---  - enabled: whether the command can be used (default: true)
--- @return Command the command. The field `id` is the name of the plugin, a dot and the given id
--- 
--- Example:
--- local focus = xoj.commands.add{ id = "toggle", label = "Focus mode", checked = false, toolbar = true,
---                                 icon = "focus-symbolic.svg", accelerator = "<Control><Shift>F9",
---                                 run = function(on) print(on and "focus" or "no focus") end }
function xoj.commands.add(opts) end

--- Runs a command of any plugin, or a built-in action which needs no value.
--- 
--- @param id string the field `id` of a command, or an Action
--- @return boolean whether it was run: false if there is none, if it needs a value, or if it is disabled
--- 
--- Example: xoj.commands.run("zoom-in")
function xoj.commands.run(id) end

--- Asks the user for values. The script does not wait: `run` gets them. The dialog closes when the user has answered,
--- when another document is opened, and when the plugin is switched off (then nothing is called).
--- 
--- A dialog is opened after an action of the user: from a command, from `release` of a tool or from `run` of another
--- dialog. From a timer, an event, a process or while the plugin is loaded it is an error; use xoj.toast there.
--- 
--- A field is a table with these entries:
---  - kind: see below. id: letters, digits, "-", "_" and ".". label: what the user reads. These three are needed
---  - description: one or two sentences more
---  - shortLabel: used in place of `label` where there is little room: in the style bar, see xoj.tools.add
---  - default: the value it begins with
---  - check: function(value, values), called when the user leaves the field and with "OK". A text which it returns
--- refuses the value and is shown below the field, nil accepts it. `values` has all fields by id. It cannot change the
--- document or open a dialog, and may run for 50 milliseconds
--- 
--- The kinds, with their own entries and their value:
---  - "switch": true or false. default: false
---  - "text": a text of one line. default: "". required: it must not be empty
---  - "number": min, max, step (default: 1). A whole number if `step` is one, else rounded to the decimals of `step`.
---    It needs a default
---  - "choice": choices, a list of texts or of {id = string, label = string}. The value is the id. default: the first
--- one
---  - "color": 0xRRGGBB. It needs a default
---  - "font": {name = "Sans Bold", size = 12}. It needs a default
---  - "file": the full path, or false if none is chosen. default: false. mode: "open" (default), "save" or "folder".
---    filter: a list such as {"*.png", "*.jpg"}. required: one must be chosen. xoj.image can read a file which the user
---    chose with "open", without the permission "files"; after a restart only if it was chosen in the preferences
--- 
--- @param opts {title:string, fields:table[], run:function, values:table, description:string, ok:string,
--- cancel:function}
---   `title` and `run` are needed, the others are optional
---  - fields: at most 50. Without any it is a question with two buttons
---  - run: function(values), called after "OK" with the value of each field by its id
---  - values: a table by id which goes before the defaults, such as what was used last. What does not fit is passed over
---  - description: a text above the fields
---  - ok: the label of the button, which should say what it does, such as "Insert"
---  - cancel: function(), called when the dialog was closed in another way
--- @return boolean true, or nil and "busy" while another dialog is open
--- 
--- Example:
--- xoj.dialog{ title = "Insert table", ok = "Insert",
---             fields = { { kind = "number", id = "rows", label = "Rows", min = 1, max = 50, default = 3 },
---                        { kind = "color", id = "color", label = "Lines", default = 0x000000 } },
---             run = function(values) print(values.rows, values.color) end }
function xoj.dialog(opts) end

--- The page which the user is on.
--- 
--- @return Page
--- 
--- Example: print(xoj.document.currentPage().number)
function xoj.document.currentPage() end

--- Changes the document. All that the function changes is one undo step. If it raises an error, runs out of time or
--- returns false, nothing has happened, and the error goes on to the caller.
--- 
--- The function sees its own changes at once, all others only when it has returned. The functions of xoj.document are
--- the same inside and outside. Not inside: another edit, commands and actions, and the functions of app which change
--- the document or open or export a file.
--- 
--- Outside of a command which the user has chosen (in an event, a timer, or at the end of a process) this needs the
--- permission "edit".
--- 
--- @param text string what the undo menu says, such as "Replace text"
--- @param run function gets nothing
--- @return boolean|nil true if the document has changed; false if the function returned false or has changed nothing;
--- nil and a reason if it cannot be changed now
--- @return string|nil "busy": the user is changing it, or writes in a text which would be changed; try again later.
--- "changed": somebody else changed it while the function ran
--- 
--- Example:
--- xoj.document.edit("Replace text", function()
---     for _, e in ipairs(xoj.document.elements()) do e:replaceText("colour", "color") end
--- end)
function xoj.document.edit(text, run) end

--- The elements of all pages and layers, the lowest ones of the first page first.
--- 
--- @param options {kind:string, hasData:boolean}|nil only elements of this kind: "stroke", "shape", "text", "formula",
--- "image", "link"; or only those on which this plugin keeps data (true) or does not (false), see Element.data
--- @return Element[]
--- 
--- Example: for _, e in ipairs(xoj.document.elements{ kind = "text" }) do print(e.text) end
function xoj.document.elements(options) end

--- Inserts an empty page, with one layer. Only inside of xoj.document.edit.
--- 
--- What is left out is as on the page before it. If that shows a page of a PDF or a picture, the new one is plain.
--- 
--- @param number integer|nil the number which it gets, default: after the last one
--- @param options {width:number, height:number, background:string, backgroundColor:integer}|nil
--- @return Page
--- 
--- Example: local page = xoj.document.insertPage(1, { background = "graph" })
function xoj.document.insertPage(number, options) end

--- The page with this number.
--- 
--- @param number integer the first one is 1
--- @return Page|nil nil if there is none
--- 
--- Example: local first = xoj.document.page(1)
function xoj.document.page(number) end

--- How many pages there are.
--- 
--- @return integer
--- 
--- Example: print(xoj.document.pageCount())
function xoj.document.pageCount() end

--- All pages, the first one first.
--- 
--- @return Page[]
--- 
--- Example: for _, page in ipairs(xoj.document.pages()) do print(page.number, page.width) end
function xoj.document.pages() end

--- Selects these elements and no others. All of them must be on one layer, which is in use on its page. Not inside of
--- xoj.document.edit. Outside of a command which the user has chosen this needs the permission "edit".
--- 
--- @param elements Element[] an empty table ends the selection
--- @return boolean|nil true, or nil and "busy" while the user does something with the elements or writes a text
--- @return string|nil
--- 
--- Example: xoj.document.select(page.layerInUse:elements{ kind = "text" })
function xoj.document.select(elements) end

--- The pages which the user has chosen in the sidebar, in their order. If none are chosen, a table with the current
--- page. These are the pages on which the commands of the page menu work.
--- 
--- @return Page[]
--- 
--- Example: for _, page in ipairs(xoj.document.selectedPages()) do print(page.number) end
function xoj.document.selectedPages() end

--- What the user has selected, the lowest one first. An empty table if nothing is.
--- 
--- @return Element[]
--- 
--- Example: for _, e in ipairs(xoj.document.selection()) do print(e.kind) end
function xoj.document.selection() end

--- Calls a function after something changed. The changes are collected and told once, when the application is idle,
--- never in the middle of an edit, a gesture or a job. All that happens in one delivery comes in this order:
--- 
---  - "documentReplaced": a document was opened, closed or made new. `pageCount`: its pages. All of them are also told
---    as edited.
---  - "pageListChanged": pages were inserted, deleted or moved. `pageCount`: how many there are
---  - "pagesEdited": the content of pages changed. `pages`: a list of {page:integer, revision:integer}, the number of
---    each page at the time of the delivery and a number which grows with each edit of it. Pages which were deleted
---    since are left out. Many pages come in several deliveries of at most 20.
---  - "selectionChanged"
---  - "currentPageChanged": `page`: the number of the current page
---  - "toolChanged": another tool was chosen (not another color or size), see app.getToolInfo()
---  - "saved": the document was saved
---  - "settingsChanged": settings of this plugin were set or removed, see xoj.settings, or changed by the user in the
---    preferences: then `origin` is "". `names`: a list of their names,
---    sorted. Setting a value which a setting has already is no change.
--- 
--- Every table has `origin`: the id of the plugin whose changes these are, or "" for the user or for several. A function
--- may change the document or a setting itself: then it is called again in the next delivery, with its own id as origin.
--- One which does this 8 times in a row without the user doing anything is switched off.
--- 
--- A call has 200 ms. A function which fails 3 times in a row is switched off until the plugin is loaded again.
--- 
--- @param event string one of the names above
--- @param run function gets the table
--- @return Subscription
--- 
--- Example:
--- local sub = xoj.events.on("pagesEdited", function(change)
---     for _, p in ipairs(change.pages) do print(p.page, p.revision) end
--- end)
function xoj.events.on(event, run) end

--- Reads a picture, a PNG or JPEG file: one in the folder of the plugin, one which the user chose in a field of the kind
--- "file" (see xoj.dialog and xoj.settings.add), or with the permission "files" any. Load it once, at the top of the
--- script, and use it in every preview and new element. Its fields `width` and `height` are its pixels.
--- 
--- Or one which the script has made or got itself: `xoj.image{ bytes = data }`, where `data` is the content of such a
--- file. The same rules hold for it. The picture of an element is Element.image.
--- 
--- Reading the file does not wait for the picture to be unpacked, which takes long for a large one. An error at once:
--- there is no such file, it may not be read, it has more than 16 MiB or 16 megapixels or a side of more than 32767
--- pixels, it is not a PNG or JPEG picture, it is a PNG which ends too soon or lacks a part, or a JPEG which ends before
--- its pixels begin. A JPEG which is cut off within its pixels is shown as far as it goes. Damaged pixels show only when
--- the picture is unpacked: then `onReady` is told, a panel shows the label in its place, and a preview or
--- layer:insert() is an error.
--- 
--- The pictures which a plugin holds have at most 100 megapixels together: those which the script or a panel still has.
--- A file with more bytes than four for each pixel counts as if it had a pixel for each four bytes.
--- 
--- @param name string|{bytes:string} the file, such as "stamp.png", or the content of one
--- @param opts? {onReady:fun(ok:boolean, message:string|nil)} onReady: called once, from the main loop, when the picture
---                                is unpacked: with true, or with false and what is wrong. Not after the plugin was
---                                switched off or loaded again
--- @return Image
--- 
--- Example: local stamp = xoj.image("stamp.png", { onReady = function(ok, why) print(ok, why) end })
function xoj.image(name, opts?) end

--- The value of a JSON text. Never an error for what is wrong with the text, as it comes from others: nil and what is
--- wrong, with the place (the bytes are counted from 1).
--- 
--- An object gives a table, a list a table which xoj.json.list() has marked. null in an object is not there (so
--- {"result":null} looks like {}); null in a list, or by itself, is xoj.json.NULL, which counts as true in an `if`:
--- compare with it. Half of a surrogate pair, which JavaScript writes when it cuts a text, becomes U+FFFD. A number
--- without fraction and exponent which fits into 64 bits is an integer, any other one a float, which keeps about 17
--- digits. Refused are what JSON does not allow (also NaN and Infinity), text which is no UTF-8 (also one which begins
--- with a byte order mark), two members of the same name, a number too large for a float, more than 128 levels, more
--- than 32 MiB and more than 1,000,000 values.
--- 
--- @param text string
--- @return any value, string|nil problem
--- 
--- Example:
--- local message, problem = xoj.json.decode(line)
--- if message == nil then xoj.toast(problem) end
function xoj.json.decode(text) end

--- The value as JSON, without line breaks: so one message is one line.
--- 
--- Possible are texts of valid UTF-8, finite numbers, true, false, xoj.json.NULL and tables of these. A table with the
--- keys 1 to n is a list, one with texts as keys an object. An empty table is an object, {}; mark it with
--- xoj.json.list() to write []. Metatables are not asked. A whole number stays one; a float is written with a fraction
--- (7 / 1 gives 7.0). The members of an object come in the order of their names. A member which is nil is not there:
--- to write "id":null, set it to xoj.json.NULL.
--- 
--- An error for anything else: a function, a text which is no UTF-8, NaN or infinity, a list with gaps, a table which
--- contains itself, more than 128 levels, more than 32 MiB, more than 1,000,000 values. What it writes, decode() reads.
--- 
--- @param value any
--- @return string
--- 
--- Example: process:write(xoj.json.encode{ type = "question", text = "Why?" } .. "\n")
function xoj.json.encode(value) end

--- Marks the table as a list and gives it back: so an empty one is written as [] and not as {}. A table with another
--- metatable is an error.
--- 
--- @param list table|nil a new one if none is given
--- @return table
--- 
--- Example: xoj.json.encode{ tools = xoj.json.list{} }  -- {"tools":[]}
function xoj.json.list(list) end

--- Adds a panel: a tab of the sidebar. What it shows is given with panel:setContent(), or for a
--- list alone with panel:setRows(), as often as something changes. A plugin has at most 4 panels.
--- 
--- There is also a command which opens it, in the menu of the plugin and in the command palette.
--- 
--- A panel which the user leaves open is open again after another document was opened, and after a start.
--- 
--- @param opts {id:string, label:string, icon:string, run:function, toggle:function, empty:string, buttons:Command[],
--- accelerator:string}
---   `id`, `label` and `icon` are needed, the others are optional. `run`, `toggle` and `empty` are about the list
---   which panel:setRows() makes; a list of panel:setContent() has its own
---  - id: letters, digits, "-", "_" and "."; other panels of the plugin have other ids
---  - label: the name of the panel, which is the tooltip of its tab
---  - icon: the name of an icon, or an image in the folder of the plugin
---  - run: function(row), called after a click on a row or Enter. It gets the table of the row
---  - toggle: function(row, on), called after a click on the box of a row or Space. The box shows what the row says: it
---    turns when the script sets the rows again, with another `checked`
---  - empty: the text in place of an empty list (default: "Nothing here"). It should say how to fill it
---  - buttons: 1 to 4 commands with an icon, as xoj.commands.add returned them: buttons at the bottom of the panel
---  - accelerator: keys which open the panel, as of xoj.commands.add
--- @return Panel the panel
--- 
--- Example:
--- local panel = xoj.panels.add{ id = "pages", label = "My pages", icon = "view-list-symbolic" }
--- local function show()
---   local rows = {}
---   for _, page in ipairs(xoj.document.pages()) do
---     rows[#rows + 1] = { id = page.id, label = "Page " .. page.number, target = page }
---   end
---   panel:setRows(rows)
--- end
--- xoj.events.on("pageListChanged", show)
--- show()
function xoj.panels.add(opts) end

--- Switches the plugin off, as the plugin manager does: it stays off until the user switches it on there. This happens
--- once the call which asks for it has returned; its timers and programs end at once.
--- 
--- Example: xoj.plugin.disable()
function xoj.plugin.disable() end

--- Returns a table of the permissions this plugin has: each of `files`, `processes`, `edit` and `everything` is true or
--- false. A plugin without `permissions=` in its plugin.ini has all of them.
--- 
--- @return {files:boolean, processes:boolean, edit:boolean, everything:boolean}
--- 
--- Example: if xoj.plugin.permissions().files then ... end
function xoj.plugin.permissions() end

--- Reads a data file from inside the plugin's own folder as a string of bytes. Works without the `files` permission.
--- Paths that leave the plugin's folder (with `..`, an absolute path outside it or a symbolic link) raise an error.
--- 
--- @param path string path relative to the plugin's folder
--- @return string|nil contents of the file, or nil and an error message if it does not exist or cannot be read
--- @return string|nil
--- 
--- Example: local data, err = xoj.plugin.readFile("data/presets.json")
function xoj.plugin.readFile(path) end

--- Loads the plugin again, with what its folder has now. This happens once the call which asks for it has returned;
--- its timers and programs end at once.
--- A plugin which was reloaded in this way cannot ask for it again while it is loaded or from initUi().
--- 
--- Example: xoj.plugin.reload()
function xoj.plugin.reload() end

--- Starts a program and lets it run beside the application. No shell is involved: every entry of `argv` reaches the
--- program as it is. The program is looked for as a shell would, in PATH. It is killed, and everything it started with
--- it, when the plugin ends (switched off, loaded again, the application closed), right after onUnload(): a program
--- which is started there does not get far, and what is written there may not arrive. A plugin can run 8 programs at
--- once.
--- 
--- @param opts {argv:string[], input:string, keepInput:boolean, env:table, cwd:string, onDone:function, onLine:function,
---   onOutput:function, onErrorLine:function}
---   only `argv` is needed. An option which does not exist is an error
---  - argv: the program and its arguments
---  - input: written to the program's input, which is closed then. Without it the input is empty. A program which does
---    not read it is no problem
---  - keepInput: true leaves the input open for process:write(), after `input` if that is given. The program then waits
---    for more until process:closeInput(), and is closed when the program ends
---  - env: variables which the program gets beside those of Xournal++, such as { LANG = "C", DEBUG = false }; false
---    takes one away. The program itself is looked for in the PATH of Xournal++, also when env gives another one. Put
---    a key here and never into `argv`, which every user of the computer can read. Names which load code into the
---    program are an error: LD_PRELOAD, LD_AUDIT, LD_LIBRARY_PATH and all which begin with DYLD_ (more may be refused
---    later). On Windows capitals do not count in names, so do not give two which differ only in them
---  - cwd: the working folder. A relative one is in the folder of the plugin, which is the default
---  - onLine: function(line, cut), called for each line of the output as soon as it is complete, without its end (\n,
---    \r\n or \r). What is left at the end without one is a line too. A line of more than 4 MiB gives its first 4 MiB,
---    without a character of UTF-8 which would be cut in two, and cut = true; the rest up to its end is thrown away
---  - onOutput: function(text), called with the output in pieces of at most 64 KiB as it arrives, also without line
---    ends. No piece ends inside of a character of UTF-8, and all pieces together are the output, byte for byte. Not
---    together with onLine
---  - onErrorLine: as onLine, for the error output
---  - onDone: called once when the program has ended, after all output, with {code:integer|nil, signal:integer|nil,
---    stdout:string|nil, stderr:string|nil, stdoutTruncated:boolean, stderrTruncated:boolean, stopped:boolean}:
---    `code` is the exit code, `signal` what ended it otherwise. `stopped` is true if process:stop() was called before
---    onDone came (or the program was stopped for its failures): output may then be missing. `stdout` is nil if onLine
---    or onOutput got it, `stderr` if onErrorLine got it. What is not listened to is collected: the first 4 MiB of each,
---    the rest is thrown away and the flag is set. The bytes are as the program wrote them, not checked to be UTF-8
--- 
--- onDone comes when the program has ended and everything which holds its output, such as what it started, has closed
--- it. What still holds it after the program has ended is waited for one second, counted only while the output is read:
--- if it writes faster than the script reads, onDone may never come by itself. process:stop() ends this at any time.
--- @return Process
--- 
--- The functions are called one after the other, in turns, so that the window goes on. While they are behind, the
--- program waits at its next write: nothing is lost, and nothing grows. Each call has 200 ms. After three failures in
--- a row the program is stopped, as with process:stop().
--- 
--- Most programs keep their output back in blocks while nobody sits at a terminal. If nothing arrives, tell the program
--- to write at once: `python3 -u`, `flush=True`, `stdbuf -oL`, an option of the program. If it reads lines, see that
--- each write() ends with "\n": without it both wait for the other.
--- 
--- With programs=name1,name2 under [plugin] in plugin.ini, only these can be started: argv[1] is one of the names,
--- without a path, and the program of this name in the PATH of Xournal++ is run. os.execute and io.popen are not there.
--- At most 12 names of at most 64 characters: with more the plugin is not loaded. The user is asked with these names
--- when the plugin is switched on, and again when a new version names another one.
--- 
--- env then sets or removes only the variables which environment=NAME1,NAME2 names, beside programs=. PATH, PATHEXT,
--- ComSpec, NoDefaultCurrentDirectoryInExePath, LD_* and DYLD_* cannot be set even when named there; on Windows in any
--- capitals. The user is not asked about these variables.
--- 
--- Neither line is a cage: an interpreter or a shell, and many other programs, can do everything the user can, and
--- arguments can often do what a variable does (`git -c core.sshCommand=...`).
--- 
--- A program which cannot be started (there is none of this name, the folder does not exist) is a Lua error. On Windows
--- a .bat or .cmd file is run by cmd.exe, which reads the arguments again: one with " % ! ^ & | < > or a line break
--- is an error for such a program. Give such text to it through its input. A batch file also splits an argument without
--- a space at , ; and =.
--- 
--- What a user wrote, or a PDF, goes through `input` or write() and not into `argv`: there a text which begins with "-"
--- is taken for an option.
--- 
--- Example:
--- local process = xoj.process.run{ argv = { "ping", "-c", "3", "example.org" },
---                                  onLine = function(line) xoj.toast(line) end }
function xoj.process.run(opts) end

--- Shows settings of this plugin to the user: on the page "Plugins" of the preferences, under a heading for each group.
--- What the user changes there is stored when the preferences are closed. The script reads it with xoj.settings.get(id),
--- which gives the default as long as nothing else was chosen, and hears of it by the event "settingsChanged".
--- 
--- Call it while the plugin is loaded, before the first xoj.settings.get(). A plugin may add 16 groups.
--- 
--- @param opts {fields:table[], title:string, description:string}
---  - fields: 1 to 50, as in xoj.dialog. The id of a field is the name of the setting. `check` is asked when the user
---    leaves the field and when the preferences are closed: a refused value is not stored
---  - title: a heading, shown behind the name of the plugin
---  - description: a text below the heading
--- @return SettingsGroup
--- 
--- Example:
--- xoj.settings.add{ title = "Stamp",
---                   fields = { { kind = "number", id = "stampWidth", label = "Width", min = 10, max = 400,
---                                default = 48 } } }
--- local width = xoj.settings.get("stampWidth")
function xoj.settings.add(opts) end

--- Reads a setting of this plugin, see xoj.settings.set. Each call gives a new table.
--- 
--- @param name string
--- @return any the value. For a field of xoj.settings.add always one of its kind: what is stored, put into its range, or
--- the default. For another name nil if there is none. If the stored text is broken, nil and what is wrong with it; it
--- stays as it is until the plugin sets or removes the setting.
--- 
--- Example: local width = xoj.settings.get("width") or 100
function xoj.settings.get(name) end

--- The names of all settings of this plugin, sorted.
--- 
--- @return string[]
--- 
--- Example: for _, name in ipairs(xoj.settings.names()) do print(name) end
function xoj.settings.names() end

--- Forgets a setting. A field of xoj.settings.add has its default then.
--- 
--- @param name string
--- @return boolean whether there was one
--- 
--- Example: xoj.settings.remove("recent")
function xoj.settings.remove(name) end

--- Keeps a value under a name, also after Xournal++ is closed. Only this plugin sees it: it is found again by the id of
--- the plugin ("id=" in plugin.ini, else the name of its folder), also after it was switched off or not installed.
--- 
--- A value is a text of valid UTF-8, a number (whole numbers stay whole numbers), true or false, or a table of these:
--- either a list (keys 1, 2, 3 and so on without gaps) or a table with texts as keys, nested at most 32 deep. Metatables
--- are not kept, and an empty table is read back as an empty table. Not stored: nil (see xoj.settings.remove),
--- functions, userdata, tables which contain themselves, NaN and infinity. A value may take up to 64 KB, as JSON text,
--- and all settings of a plugin 1 MB; larger data belongs into a file, see app.getFolder().
--- 
--- For a field of xoj.settings.add, a value which the field cannot have is an error. Its `check` is not asked. Calling
--- this from the "check" of a field is an error.
--- 
--- @param name string 1 to 128 bytes of valid text
--- @param value any
--- 
--- Example: xoj.settings.set("recent", { "a.pdf", "b.pdf" })
function xoj.settings.set(name, value) end

--- The size which words take in an item of a drawing (kind "text"), without its anchor: in points in the preview of a
--- tool. A text there is never hinted, so this size holds at every zoom.
--- 
--- @param text string
--- @param font {name:string, size:number}|nil as of a text item; nil, or a part left out: that of a new text element
--- @param width number|nil where the lines break
--- @return number width
--- @return number height
--- 
--- Example:
--- local width, height = xoj.textSize("Total: 12", { name = "Sans", size = 10 })
function xoj.textSize(text, font, width) end

--- Calls a function again and again, until the timer is removed or the plugin ends. The function gets the timer, so that
--- it can remove it: a function which is to run once does that.
--- 
--- The next call comes `ms` milliseconds after the last one returned. Calls are not piled up: while a job blocks the
--- application or a gesture runs, the function waits, and is called once afterwards.
--- 
--- A call has 200 ms. A function which fails 3 times in a row is ended.
--- 
--- @param ms integer milliseconds between two calls, at least 50
--- @param run function gets the Timer
--- @return Timer
--- 
--- Example, once after a second:
--- xoj.timer(1000, function(timer)
---     timer:remove()
---     xoj.toast("One second later")
--- end)
function xoj.timer(ms, run) end

--- Shows a short message above the canvas for a few seconds. The text is plain text, never markup. It is shown on as
--- many lines as it needs, and is cut after 200 characters or 5 lines of its own. A plugin has at most one message at a
--- time: while it is there, a new one changes its text instead of showing another. Before the window is up, the message
--- waits for it.
--- 
--- @param text string
--- 
--- Example: xoj.toast("Saved to git")
function xoj.toast(text) end

--- Adds a tool of the canvas. It is chosen like the other tools: from the menu of the plugin, the command palette, its
--- button at the end of the toolbar or a key. A plugin has at most 16.
--- 
--- While the pen is down, `press` and `move` return the preview, which is painted over the page and is no part of the
--- document. `release` changes the document with xoj.document.edit(), which makes one undo step. Each function may run
--- for 50 milliseconds. `press`, `move` and `cancel` cannot change anything.
--- 
--- app.getToolInfo("active") gives the type "none" while such a tool is chosen.
--- 
--- The functions get `e` and `g`. `g` is a table which is new for each press, for what the script keeps during the
--- gesture. `e` has:
---  - x, y: the place on the page, in points. start: {x, y} of the press
---  - force: the pressure of the pen, 1 without one. device: "pen", "eraser", "mouse" or "touch"
---  - shift, control, alt: whether the key is held
---  - page, layer: the page of the press and its current layer
---  - color, lineWidth: what the tool is set to, if it has "color" or "widths"
--- `cancel` gets only `g`: it is called instead of `release` when the gesture is broken off.
--- 
--- The preview is a list of items. nil keeps the preview, false or an empty list removes it. The last one is on top.
--- An item is an element as layer:insert() takes it (kind "shape" with "rectangle" or "ellipse", "text" with x, y, font
--- and color, or "image"), or one of the two which only a preview has:
---  - {kind = "path", points = {x1, y1, x2, y2, ...} or {{x = , y = }, ...}, or steps = {{"move", x, y},
---    {"line", x, y}, {"curve", x1, y1, x2, y2, x, y}, {"arc", cx, cy, r, from, to}, {"close"}}, close = boolean,
---    color = color, lineWidth = number, fill = color or gradient, opacity = 0..1, fillOpacity = 0..1}
---    An arc is in degrees, clockwise, 0 is on the right. A gradient is {from = {x = , y = }, to = {x = , y = }, stops}
---    or {center = {x = , y = }, radius = number, stops}, with stops = {{color = , opacity = 0..1, at = 0..1}, ...}
---  - {kind = "group", x = , y = , scale = , angle = , clip = {x = , y = , width = , height = }, item, ...}: the items
---    are moved, scaled, turned (degrees, clockwise) and clipped, up to 8 deep
--- A text of a preview may also have anchor = "top-left" (default), "top", "top-right", "left", "center", "right",
--- "bottom-left", "bottom" or "bottom-right": which point of it is at x, y, and width = number, where lines break.
--- See xoj.textSize() and docs/plugins/drawing.md. A preview has at most 1000 items (those of its groups included),
--- 40 items with a gradient, 4000 points and steps and 10000 bytes of text.
--- 
--- @param opts {id:string, label:string, press:function, move:function, release:function, cancel:function, icon:string,
--- description:string, cursor:string, color:integer, widths:number[], accelerator:string, canvasKey:string,
--- toolbar:boolean, deviceButtons:boolean, options:(string|table)[]}
---   `id`, `label` and `press` are needed, the others are optional
---  - id: letters, digits, "-", "_" and "."; other tools of the plugin have other ids
---  - icon: the name of an icon, or an image in the folder of the plugin
---  - cursor: "crosshair" (default), "arrow", "pointer", "text", "move" or "none"
---  - color: if given, the tool has a color of its own, which starts with this one
---    and is chosen in the style bar
---  - widths: five widths in points, from very fine to very thick. If given, the tool has a width of its own,
---    which starts with the third one and is chosen in the style bar
---  - options: up to 8, which the style bar offers behind the color and the width while the tool is chosen. Each is the
---    id of a field of xoj.settings.add, or a table as in its `fields`, which is then no setting in the preferences. In
---    both cases read it with xoj.settings.get(id): a change is stored at once
---  - accelerator, canvasKey: as of xoj.commands.add
---  - toolbar: whether there is a button at the end of the toolbar (default: true)
---  - deviceButtons: whether the preferences offer the tool for a button of the pen or the mouse (default: true)
--- @return Tool the tool. The field `id` is the id of the plugin, a dot and the given id
--- 
--- Example:
--- local dot = xoj.tools.add{ id = "dot", label = "Dot",
---                            press = function(e) return {{kind = "shape", shape = "ellipse",
---                                                         x = e.x - 3, y = e.y - 3, width = 6, height = 6}} end }
function xoj.tools.add(opts) end

---@alias Action
---| "new-file"
---| "open"
---| "annotate-pdf"
---| "save"
---| "save-as"
---| "export-as-pdf"
---| "export-as"
---| "export-selected-pages"
---| "print"
---| "print-selected-pages"
---| "quit"
---| "arrange-selection-order"
---| "align-selection"
---| "align-to"
---| "align-to-chosen"
---| "align-to-next"
---| "space-selection"
---| "undo"
---| "redo"
---| "cut"
---| "copy"
---| "paste"
---| "search"
---| "select-all"
---| "delete"
---| "edit-link"
---| "move-selection-layer-up"
---| "move-selection-layer-down"
---| "rotation-snapping"
---| "grid-snapping"
---| "preferences"
---| "paired-pages-mode"
---| "paired-pages-offset"
---| "presentation-mode"
---| "fullscreen"
---| "show-sidebar"
---| "show-toolbar"
---| "set-layout-vertical"
---| "set-layout-right-to-left"
---| "set-layout-bottom-to-top"
---| "set-columns-or-rows"
---| "zoom-in"
---| "zoom-out"
---| "zoom-100"
---| "zoom-fit"
---| "zoom"
---| "goto-first"
---| "goto-previous"
---| "goto-page"
---| "goto-next"
---| "goto-last"
---| "goto-next-annotated-page"
---| "goto-previous-annotated-page"
---| "navigate-back"
---| "navigate-forward"
---| "new-page-before"
---| "new-page-after"
---| "new-page-at-end"
---| "duplicate-page"
---| "move-page-towards-beginning"
---| "move-page-towards-end"
---| "append-new-pdf-pages"
---| "insert-pdf-pages"
---| "rotate-page-cw"
---| "rotate-page-ccw"
---| "rotate-page-180"
---| "configure-page-template"
---| "delete-page"
---| "paper-format"
---| "paper-background-color"
---| "select-tool"
---| "select-default-tool"
---| "tool-draw-shape-recognizer"
---| "tool-draw-rectangle"
---| "tool-draw-diamond"
---| "tool-draw-ellipse"
---| "tool-draw-arrow"
---| "tool-draw-double-arrow"
---| "tool-draw-coordinate-system"
---| "tool-draw-line"
---| "tool-draw-spline"
---| "setsquare"
---| "compass"
---| "tool-pen-size"
---| "tool-pen-line-style"
---| "tool-pen-fill"
---| "tool-pen-fill-opacity"
---| "tool-eraser-size"
---| "tool-eraser-type"
---| "tool-highlighter-size"
---| "tool-highlighter-fill"
---| "tool-highlighter-fill-opacity"
---| "tool-select-pdf-text-marker-opacity"
---| "toggle-touch-drawing"
---| "audio-record"
---| "audio-pause-playback"
---| "audio-stop-playback"
---| "audio-seek-forwards"
---| "audio-seek-backwards"
---| "select-font"
---| "font"
---| "text-alignment"
---| "text-justify"
---| "text-bold"
---| "text-italic"
---| "text-underline"
---| "text-strikethrough"
---| "text-superscript"
---| "text-subscript"
---| "text-highlight"
---| "plugin-manager"
---| "help"
---| "demo"
---| "about"
---| "tool-size"
---| "tool-fill"
---| "tool-fill-opacity"
---| "tool-color"
---| "select-color"
---| "pick-color"
---| "layer-show-all"
---| "layer-hide-all"
---| "layer-new-above-current"
---| "layer-new-below-current"
---| "layer-copy"
---| "layer-move-up"
---| "layer-move-down"
---| "layer-delete"
---| "layer-merge-down"
---| "layer-rename"
---| "layer-goto-next"
---| "layer-goto-previous"
---| "layer-goto-top"
---| "layer-active"
---| "position-highlighting"
---| "command-palette"
---| "show-shortcuts"
---| "main-menu"

---@enum
app.C = {
    ToolSize_veryThin = 0,
    ToolSize_thin = 1,
    ToolSize_medium = 2,
    ToolSize_thick = 3,
    ToolSize_veryThick = 4,
    ToolSize_none = 5,
    Tool_none = 0,
    Tool_pen = 1,
    Tool_eraser = 2,
    Tool_highlighter = 3,
    Tool_text = 4,
    Tool_image = 5,
    Tool_selectRect = 6,
    Tool_selectRegion = 7,
    Tool_selectMultiLayerRect = 8,
    Tool_selectMultiLayerRegion = 9,
    Tool_selectObject = 10,
    Tool_playObject = 11,
    Tool_verticalSpace = 12,
    Tool_hand = 13,
    Tool_drawRect = 14,
    Tool_drawEllipse = 15,
    Tool_drawArrow = 16,
    Tool_drawDoubleArrow = 17,
    Tool_drawCoordinateSystem = 18,
    Tool_drawSpline = 19,
    Tool_selectPdfTextLinear = 20,
    Tool_selectPdfTextRect = 21,
    Tool_laserPointerPen = 22,
    Tool_laserPointerHighlighter = 23,
    Tool_link = 24,
    Tool_latex = 25,
    Tool_smartSelect = 26,
    Tool_shape = 27,
    EraserType_none = 0,
    EraserType_default = 1,
    EraserType_whiteout = 2,
    EraserType_deleteStroke = 3,
    OrderChange_bringToFront = 0,
    OrderChange_bringForward = 1,
    OrderChange_sendBackward = 2,
    OrderChange_sendToBack = 3,
    Alignment_left = 0,
    Alignment_center = 1,
    Alignment_right = 2,
}
