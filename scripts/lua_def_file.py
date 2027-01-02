#!/usr/bin/env python

import glob
import io
import re
import sys
import os.path

# Where Lua finds the functions of a luaL_Reg table, for those which are not in "app"
LUA_TABLES = {"commandsFunctions": "xoj.commands.", "commandMethods": "Command:",
              "pluginFunctions": "xoj.plugin.", "eventsFunctions": "xoj.events.",
              "subscriptionMethods": "Subscription:", "timerFunctions": "xoj.", "timerMethods": "Timer:",
              "jsonFunctions": "xoj.json.", "processFunctions": "xoj.process.", "processMethods": "Process:", "toastFunctions": "xoj.",
              "settingsFunctions": "xoj.settings.", "settingsGroupMethods": "SettingsGroup:", "imageFunctions": "xoj.", "textFunctions": "xoj.", "formsFunctions": "xoj.", "toolsFunctions": "xoj.tools.",
              "toolMethods": "Tool:", "panelsFunctions": "xoj.panels.", "panelMethods": "Panel:", "documentFunctions": "xoj.document.", "pageMethods": "Page:",
              "layerMethods": "Layer:", "elementMethods": "Element:"}

# The fields of the handles of xoj.document: name -> (type, what it is). The names are checked against the sources
COLOR = "integer"
DATA = ("what this plugin keeps on it, saved in the file and copied with it: a table, text, number or boolean, as in "
        "xoj.settings.set; nil if there is nothing. Other plugins do not see it. A copy: e.data.x = 1 changes nothing, "
        "set it as a whole, or to nil. An error if what is stored is broken")
HANDLE_FIELDS = {
    "Page": ("A page of the document. Its fields can be set inside of xoj.document.edit", {
        "id": ("integer", "read only. Two handles of the same page are equal by ==; use the id as the key of a table"),
        "number": ("integer", "read only, the first one is 1"),
        "width": ("number", "in points, 1/72 inch"),
        "height": ("number", "in points"),
        "background": ("string", "\"plain\", \"ruled\", \"lined\", \"staves\", \"graph\", \"dotted\", \"isodotted\", "
                                 "\"isograph\"; to read only \"pdf\" and \"image\""),
        "backgroundColor": (COLOR, "0xRRGGBB"),
        "pdfPage": ("integer|nil", "read only, the number of the page of the PDF which it shows"),
        "layerInUse": ("Layer|nil", "read only, the one which the user draws on; nil if it is the background"),
        "revision": ("integer", "read only, another one after each change of the page"),
        "data": ("any", DATA),
    }),
    "Layer": ("A layer of a page. Its fields can only be read, but for data", {
        "id": ("integer", "see Page"),
        "number": ("integer", "the lowest one is 1"),
        "page": ("Page", ""),
        "name": ("string", "\"\" if it has none"),
        "visible": ("boolean", ""),
        "data": ("any", DATA),
    }),
    "Element": ("An element on a page. Its fields can be set inside of xoj.document.edit. Which ones there are depends "
                "on its kind; the others are nil. false is \"none\", and xoj.document.MIXED is there when the words of "
                "a text differ", {
        "id": ("integer", "read only, see Page"),
        "kind": ("string", "read only: \"stroke\", \"shape\", \"text\", \"formula\", \"image\", \"link\""),
        "page": ("Page", "read only"),
        "layer": ("Layer", "read only, see Element:moveTo"),
        "x": ("number", "the left side of its box. Setting it moves the element"),
        "y": ("number", "the upper side"),
        "width": ("number", "read only, of its box, without the thickness of its line"),
        "height": ("number", "read only"),
        "link": ("string|Page|false", "where a click on the element leads: an address, a page of this document, or "
                                      "false: nowhere. \"#page=5\" is the same as the fifth page. That of a text is "
                                      "the one of the whole text, not those of its words. The page may have been "
                                      "deleted since, see Page:exists"),
        "image": ("Image|nil", "the picture of an \"image\". Setting another one, from xoj.image or of an element, "
                               "stretches it into the same place"),
        "data": ("any", DATA),
    }),
}
# The properties of elements, see src/core/model/kinds/ElementKind.h
ELEMENT_PROPERTIES = {
    "color": (COLOR, "of the line, 0xRRGGBB. An opacity is a property of its own"),
    "lineWidth": ("number", "in points"),
    "lineStyle": ("string", "\"plain\", \"dash\", \"dashdot\", \"dot\", or dashes of your own such as \"cust: 6 3\""),
    "fill": (COLOR + "|false", "a color of its own for a shape. false: not filled"),
    "fillOpacity": ("number|false", "above 0, up to 1"),
    "opacity": ("number", "of a shape, above 0, up to 1"),
    "corners": ("string", "of a shape: \"sharp\", \"round\""),
    "pathMode": ("string", "of a line or arrow: \"sharp\", \"curved\""),
    "startHead": ("string", "of a line or arrow: \"none\", \"arrow\", \"triangle\", \"dot\", ..."),
    "endHead": ("string", "see startHead"),
    "tool": ("string", "read only, what a stroke was drawn with: \"pen\", \"highlighter\", \"eraser\""),
    "shape": ("string", "read only: \"rectangle\", \"diamond\", \"ellipse\", \"line\", \"arrow\""),
    "points": ("{x:number, y:number, width:number|nil}[]", "a copy: set it as a whole. width: of the line there, for all or none"),
    "text": ("string", "new words have one look"),
    "font": ("{name:string, size:number}", "of the words without one of their own. A copy: set it as a whole"),
    "textFont": ("{name:string, size:number}|userdata", "of all words"),
    "fontFamily": ("string|userdata", ""),
    "fontSize": ("number|userdata", ""),
    "bold": ("boolean|userdata", ""),
    "italic": ("boolean|userdata", ""),
    "underline": ("boolean|userdata", ""),
    "strikethrough": ("boolean|userdata", ""),
    "superscript": ("boolean|userdata", ""),
    "subscript": ("boolean|userdata", ""),
    "textColor": (COLOR + "|userdata", "of the words, also of the label of a shape"),
    "textHighlight": (COLOR + "|false|userdata", ""),
    "textHighlightOpacity": ("number|false|userdata", "false: no word is highlighted"),
    "textAlignment": ("string", "\"left\", \"center\", \"right\""),
    "justify": ("boolean", ""),
    "wrap": ("number|false", "of a text: how long a line is at most, in points before the text was stretched. false: "
                             "a line only ends where the text has a line break"),
}

# def gather_functions(file_name:str):
def gather_functions(file_name):
    '''
    Gathers the Lua functions defined in the given file

        Parameters:
            file_name (str): Path to the file to process

        Yields:
            (c_function_name (str), lua_function_name with its table (str), such as "app.export")

        Assumption: the file has its functions in "const luaL_Reg <name>[] = {...};". A file without such a table and
        without any applib_ function is a helper of the others and gives nothing
    '''
    with open(file_name, 'r') as file:
        content = file.read()

    tables = re.findall(r'const (?:\w+::)*(?:luaL_Reg|ApiReg) (?:\w+::)*(\w+)\[\] = \{(.*?)\};', content, re.DOTALL)
    if not tables and "applib_" in content:
        raise Exception(f"No ApiReg/luaL_Reg table found in {file_name} -> is this file really defining the lua-API?")

    for table_name, table in tables:
        prefix = LUA_TABLES.get(table_name, "app.")
        for lua_name, c_name in re.findall(r'\{"([^"]*)",\s*(applib_\w+)(?:,[^}]*)?\}', table):
            yield (c_name, prefix + lua_name)


# def docs_for_functions(file_name:str, functions: dict[str, str]):
def docs_for_functions(file_name, functions):
    '''
    Search for doc-comments for given functions in given file

        Parameters:
            file_name (str): Path to the file to process
            functions (dict[str,str]): mapping c_function_name -> lua_function_name

        Yields:
            (lua_function_name (str), comments (list[str]), params (list[str]))
    '''
    # define the regex pattern and compile them only once for multiple use later

    # patterns to detect start/end of the comment
    start_pattern = re.compile(r'\s*/\*\*')
    end_pattern = re.compile(r'(.*\*/)')

    # patterns to extract information
    extract_func = re.compile(r'\s*static.*?(applib_\w+)\(')
    extract_param = re.compile(r'\s*@param\s+([^\s]+)')

    # pattern to replace the C comment prefix (' *') with the one of lua(LS) ('---')
    repl_comment_prefix = re.compile(r'^\s\*\s?')

    # works like a simple state maching -> define possible states here
    STATE_SEARCHING     = 0 # searching for doc-comment
    STATE_COLLECTING    = 1 # collect the doc-comment
    # check if the line following the doc-comment references a function given
    # in 'functions'
    STATE_CHECKING_FUNC = 2

    with open(file_name, 'r') as file:
        # collect the lines with a doc-comment
        comments = list()
        # collect the parameters referenced in the doc-comment
        params = list()
        # start in searching state
        state = STATE_SEARCHING

        for line in file:
            skip_empty = False
            # strip only one trailing newline
            if line[-1] == "\n": line = line[:-1]
            # switch-case over the state
            # ATTENTION: working with if, no elif => continue needed
            if state == STATE_SEARCHING:
                # search for a line starting the doc-comment
                if start_pattern.match(line):
                    state = STATE_COLLECTING
                    # replace the comment prefix
                    line = start_pattern.sub("", line, count=1)
                    skip_empty = True
                    # fallthrough-like to collect this line as usual
                    # 1. line might contain parameter
                    # 2. line might also end the comment as well
            if state == STATE_COLLECTING:
                # check if line ends the comment
                match = end_pattern.match(line)
                if match:
                    skip_empty = True
                    state = STATE_CHECKING_FUNC
                    line = match.groups()[0]
                    line = end_pattern.sub("", line, count=1)
                # check if the line contains the declaration of a parameter
                match = extract_param.search(line)
                if match:
                    params.append(match.groups()[0])
                # collect the line after replacing the leading comment prefix
                line = repl_comment_prefix.sub("", line, count=1)
                if line != "" or not skip_empty:
                    comments.append("--- " + line)
                continue
            if state == STATE_CHECKING_FUNC:
                # check if function given in 'functions' is declared in the line
                match = extract_func.match(line)
                if match and match.groups()[0] in functions:
                    yield (functions[match.groups()[0]], comments, params)
                    # remove function to ensure the doc is only emitted once
                    # and to mark it as processed
                    del functions[match.groups()[0]]
                # re-initialize state variables
                comments = list()
                params = list()
                state = STATE_SEARCHING
                continue

        # 'functions' only contains the unprocessed functions -> check if there
        # are any left
        if len(functions) > 0:
            raise Exception(f"doc strings for functions [{', '.join(functions.values())}] missing")

# def fmt_luaLS_def(file, function_name:str, comments:list[str] = [], params:list[str] = []):
def fmt_luaLS_def(file, function_name, comments = [], params = []):
    '''
    Emit code for a luaLS definition to given file for a function

        Parameters:
            file (file): file to which to emit the code
            function_name (str): name of the function to declare, with its table
            comments (list[str]): doc-comment for the function
            params (list[str]): parameters of the function in the order defined
                in the doc-comment.

        Note: The order of the parameters in the doc-comment is also being used
            for the ordering of the function's parameter ordering. Therefore,
            you must specify the parameters of the function in the correct order
            in the doc-comment.
    '''
    if len(comments) > 0:
        print("\n".join(comments), file=file)
    print(f"function {function_name}({', '.join(params)}) end\n", file=file)

def check_names(what, described, in_source):
    if set(described) != set(in_source):
        raise Exception(f"{what}: described here but not there: {sorted(set(described) - set(in_source))}, "
                        f"there but not described: {sorted(set(in_source) - set(described))}")

def print_handles(file, api_file, kinds_file):
    '''
    Emit the classes Page, Layer and Element with their fields
    '''
    with open(api_file, 'r') as f:
        api = f.read()
    with open(kinds_file, 'r') as f:
        properties = re.findall(r'^inline constexpr std::string_view \w+ = "(\w+)";', f.read(), re.MULTILINE)
    check_names("Properties of elements", ELEMENT_PROPERTIES, properties)
    for handle, (what, fields) in HANDLE_FIELDS.items():
        table = re.search(rf'> {handle.upper()}_FIELDS\[\] = \{{(.*?)^\}};', api, re.DOTALL | re.MULTILINE)
        if not table:
            raise Exception(f"No table with the fields of {handle} in {api_file}")
        check_names(f"Fields of {handle}", fields, re.findall(r'^ {8}\{"(\w+)",', table.group(1), re.MULTILINE))
        print(f"---{what}", file=file)
        print(f"---@class {handle}", file=file)
        for name, (kind, text) in fields.items():
            print(f"---@field {name} {kind} {text}".rstrip(), file=file)
        if handle == "Element":
            for name, (kind, text) in ELEMENT_PROPERTIES.items():
                kind += "" if kind.endswith("|nil") else "|nil"
                print(f"---@field {name} {kind} {text}".rstrip(), file=file)
        print(f"local {handle} = {{}}\n", file=file)

def api_version(file_name):
    with open(file_name, 'r') as f:
        match = re.search(r'constexpr int API_VERSION = (\d+);', f.read())
    if not match:
        raise Exception(f"API_VERSION not found in {file_name}")
    return match.group(1)

def insertActions(file_name):
    start_pattern = re.compile(r'constexpr\s+const\s+char\*\s+ACTION_NAMES\[\]\s*=\s*{')

    with open(file_name, 'r') as file:
        inside_array = False
        for line in file:
            line = line.strip()

            if not inside_array:
                if re.match(start_pattern, line):
                    inside_array = True
            else:
                if '}' in line:
                    content = line[:line.find('}')]
                    print(f"---| {re.search(r'(".*?")', content).group(1)}", file=f_out)
                    break
                else:
                    print(f"---| {re.search(r'(".*?")', line).group(1)}", file=f_out)

def insertValuesForEnum(name, prefix, file_name):
    with open(file_name, 'r') as f:
        content = f.read()

        # Pattern to match the following two forms (with word boundaries):
        # 1. name{"string1", ...};
        # 2. name = { "string1", ...};
        pattern = rf'\b{re.escape(name)}\s*(?:=\s*)?\{{([^}}]*)\}}\s*;'
        match = re.search(pattern, content, re.MULTILINE | re.DOTALL)

        if not match:
            raise Exception (f"Enum {name} not found")

        # Extract the inside of the braces
        inside = match.group(1)

        # Find all string literals inside the braces
        string_pattern = r'"([^"]*)"'
        matches = re.findall(string_pattern, inside)

        count = 0
        for match in matches:
            print(f"    {prefix}_{match} = {count},", file=f_out)
            count += 1



def insertToolNames(prefix, file_name):
    """Extract tool names from the TOOL_SPECS table: entries look like {TOOL_PEN, "pen", ...}"""
    with open(file_name, 'r') as f:
        content = f.read()

    match = re.search(r'\bTOOL_SPECS\s*\{\{(.*?)\n\}\}\s*;', content, re.DOTALL)
    if not match:
        raise Exception(f"Tool spec table TOOL_SPECS not found in {file_name}")

    names = re.findall(r'\{\s*TOOL_\w+\s*,\s*"([^"]*)"', match.group(1))
    if not names:
        raise Exception(f"No tool names found in TOOL_SPECS of {file_name}")

    for count, name in enumerate(names):
        print(f"    {prefix}_{name} = {count},", file=f_out)


if __name__ == "__main__":
    # argument handling
    if len(sys.argv) > 3:
        print(f"Usage: {sys.argv[0]} [folder with the files of the API] [output path]")
        quit(-1)

    folder = sys.argv[1] if len(sys.argv) >= 2 else "src/core/plugin/api"
    fn_out = sys.argv[2] if len(sys.argv) >= 3 else "plugins/luapi_application.def.lua"
    file_names = sorted(glob.glob(os.path.join(folder, "*.cpp")))
    if not file_names:
        raise Exception(f"No files of the API in {folder}")

    # real work. The output file is written at the end, so that a failure does not leave half of it
    with io.StringIO() as f_out:
        print("---@meta", file=f_out)
        print("app = {}", file=f_out)

        # Add functions, sorted by name: moving one to another file changes nothing
        definitions = dict()
        for file_name in file_names:
            funcs = dict(gather_functions(file_name))
            registered = dict(funcs)
            for name, comments, params in docs_for_functions(file_name, funcs):
                definitions[name] = (comments, params)
            for name in registered.values():
                if name not in definitions:
                    raise Exception(f"No doc comment for {name} in {file_name}")
        for name in sorted(name for name in definitions if name.startswith("app.")):
            fmt_luaLS_def(f_out, name, *definitions[name])

        # The module "xoj"
        print("xoj = {}\n", file=f_out)
        print("---The newest version of the plugin interface which this Xournal++ has.", file=f_out)
        print("---A plugin says which one it needs with \"api=\" under [plugin] in its plugin.ini.", file=f_out)
        print("---@type integer", file=f_out)
        print(f"xoj.apiVersion = {api_version('src/core/plugin/luapi_application.h')}\n", file=f_out)
        print("---A command which the plugin has added", file=f_out)
        print("---@class Command", file=f_out)
        print("---@field id string", file=f_out)
        print("local Command = {}\n", file=f_out)
        print("xoj.commands = {}\n", file=f_out)
        print_handles(f_out, os.path.join(folder, "Document.cpp"), "src/core/model/kinds/ElementKind.h")
        print("---Reads and changes the open document", file=f_out)
        print("xoj.document = {}\n", file=f_out)
        print("---The value of a property for which the words of a text differ. It cannot be set.", file=f_out)
        print("---@type userdata", file=f_out)
        print("xoj.document.MIXED = nil\n", file=f_out)
        print("---What this plugin keeps in the document, saved in the file: see Element.data. It is known by the id of the", file=f_out)
        print("---plugin: give it one with \"id=\" in plugin.ini. One value may take 64 KB, and all data of a plugin in a", file=f_out)
        print("---document 1 MB. Set it inside of xoj.document.edit.", file=f_out)
        print("---@type any", file=f_out)
        print("xoj.document.data = nil\n", file=f_out)
        print("---A subscription to an event, see xoj.events.on", file=f_out)
        print("---@class SettingsGroup", file=f_out)
        print("local SettingsGroup = {}\n", file=f_out)
        print("---@class Subscription", file=f_out)
        print("local Subscription = {}\n", file=f_out)
        print("xoj.events = {}\n", file=f_out)
        print("---A picture, see xoj.image", file=f_out)
        print("---@class Image", file=f_out)
        print("---@field width integer in pixels", file=f_out)
        print("---@field height integer", file=f_out)
        print("---@field bytes string the content of the picture file, as it is", file=f_out)
        print("---@field format string|nil \"png\" or \"jpeg\"; that of an element can be another one, such as "
              "\"gif\", or nil: not known", file=f_out)
        print("local Image = {}\n", file=f_out)
        print("---A tool which the plugin has added, see xoj.tools.add", file=f_out)
        print("---@class Tool", file=f_out)
        print("---@field id string", file=f_out)
        print("local Tool = {}\n", file=f_out)
        print("xoj.tools = {}\n", file=f_out)
        print("---A tab of the plugin in the sidebar, see xoj.panels.add", file=f_out)
        print("---@class Panel", file=f_out)
        print("---@field id string read only", file=f_out)
        print("---@field selected table|nil read only, the marked row: the table which the script gave", file=f_out)
        print("local Panel = {}\n", file=f_out)
        print("xoj.panels = {}\n", file=f_out)
        print("---A running timer, see xoj.timer", file=f_out)
        print("---@class Timer", file=f_out)
        print("local Timer = {}\n", file=f_out)
        print("---A running program, see xoj.process.run", file=f_out)
        print("---@class Process", file=f_out)
        print("local Process = {}\n", file=f_out)
        print("xoj.process = {}\n", file=f_out)
        print("---Reads and writes JSON", file=f_out)
        print("xoj.json = {}\n", file=f_out)
        print("---Stands for null: written as null, and read where a list or the text itself says null.", file=f_out)
        print("---@type userdata", file=f_out)
        print("xoj.json.NULL = nil\n", file=f_out)
        print("---What the plugin keeps between starts of Xournal++", file=f_out)
        print("xoj.settings = {}\n", file=f_out)
        print("---The plugin itself. It may also have a global function onUnload(), which is called before the plugin is", file=f_out)
        print("---switched off or loaded again (not when the program ends). It gets little time, and an error in it does", file=f_out)
        print("---not stop the unloading.", file=f_out)
        print("---Under [plugin] in plugin.ini, \"permissions=\" lists what the plugin needs as a comma-separated list of:", file=f_out)
        print("---\"files\" (read and write files outside the plugin's folder), \"processes\" (run other programs), \"edit\"", file=f_out)
        print("---(change the document from an event, timer or process callback) or \"everything\". An empty value asks for", file=f_out)
        print("---none of these; omitting the key counts as \"everything\".", file=f_out)
        print("---Only \"everything\" gives the debug library, C modules, os.exit, os.setlocale, and an audio recording which", file=f_out)
        print("---the user did not ask for.", file=f_out)
        print("xoj.plugin = {}\n", file=f_out)
        for name in sorted(name for name in definitions if not name.startswith("app.")):
            fmt_luaLS_def(f_out, name, *definitions[name])

        # Add alias for actions
        print("---@alias Action", file=f_out)
        insertActions("src/core/enums/generated/Action.NameMap.generated.h")
        print("", file=f_out)

        # Add enum values
        print("---@enum", file=f_out)
        print("app.C = {", file=f_out)
        insertValuesForEnum("toolSizeNames", "ToolSize", "src/core/control/ToolEnums.h")
        insertToolNames("Tool", "src/core/control/ToolEnums.cpp")
        insertValuesForEnum("eraserTypeNames", "EraserType", "src/core/control/ToolEnums.h")
        insertValuesForEnum("orderChangeNames", "OrderChange", "src/core/control/tools/EditSelection.h")
        insertValuesForEnum("NAMES", "Alignment", "src/core/model/TextAlignment.h")
        print("}", file=f_out)

        with open(fn_out, 'w') as file:
            file.write(f_out.getvalue())
