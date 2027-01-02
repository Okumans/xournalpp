# The document: pictures, links and the width of a text

`xoj.document` reads and changes the document: pages, layers and elements. The names of all functions and fields are in
`plugins/luapi_application.def.lua`. This page explains some of the fields of an element. All of them are set inside of
`xoj.document.edit`.

## Pictures

`e.image` is the picture of an element of the kind `"image"`, and `nil` for all others. `xoj.image` gives the same sort
of value.

| Field | |
|---|---|
| `width`, `height` | in pixels |
| `bytes` | the content of the picture file, as it is |
| `format` | `"png"` or `"jpeg"`. That of an element can be another one, such as `"gif"`, or `nil`: not known |

Each reading of `e.image` gives a new value, which counts for itself in the limits below and in a panel: keep it in a
variable if you need it more than once.

Setting `e.image` stretches the new picture into the place of the old one. For a picture with other proportions, insert
a new element and remove the old one.

`xoj.image{ bytes = data }` makes a picture out of the content of a PNG or JPEG file. The limits are those of a file: 16
MiB and 16 megapixels, and 100 megapixels for all pictures which the plugin holds. A file with more bytes than four for
each pixel counts as if it had a pixel for each four bytes. What is wrong with the bytes is an error, so use `pcall` for
bytes of others.

```lua
-- Gives the selected pictures the one of the first
xoj.commands.add{ id = "same", label = "Show the First Picture Everywhere", run = function()
  local first
  xoj.document.edit("Replace pictures", function()
    for _, e in ipairs(xoj.document.selection()) do
      if e.kind == "image" then
        first = first or e.image
        e.image = first
      end
    end
  end)
end }
```

A picture of the document can be larger than `xoj.image` allows, or of another format. It can be read and copied to
other elements, but a panel or a preview cannot show it: that is an error.

## Links

`e.link` is where a click on the element leads, for every kind of element:

| Value | |
|---|---|
| a text | an address, such as `"https://example.org"`, of at most 8000 bytes |
| a `Page` | a page of the same document. It stays the same page when pages are moved |
| `false` | nowhere |

`"#page=5"` means the fifth page, as in the file, and is read as that `Page`. If there is no such page, it is an error.
A page which was deleted after the link was made is still given: ask `e.link:exists()`.

The link of a text element is the one of the whole text. Words in it can have links of their own, which are not in
`e.link`. `layer:insert` takes `link`, too.

```lua
-- Puts a list of all pages on the page, in which each line is a link
xoj.commands.add{ id = "contents", label = "Insert List of Pages", run = function()
  xoj.document.edit("Insert list of pages", function()
    local layer = xoj.document.currentPage():insertLayer(nil, { name = "Pages" })
    for i, page in ipairs(xoj.document.pages()) do
      layer:insert{ kind = "text", text = "Page " .. i, x = 50, y = 30 + 20 * i, link = page }
    end
  end)
end }
```

## The width of a text

`e.wrap` is how long a line of a text is at most, in points, and `false` if a line only ends where the text has a line
break. If the text was stretched with the mouse, the number is the width before that.

```lua
-- Makes the selected texts as wide as half a page
xoj.commands.add{ id = "half", label = "Wrap at Half the Page", run = function()
  xoj.document.edit("Wrap text", function()
    for _, e in ipairs(xoj.document.selection()) do
      if e.kind == "text" then e.wrap = e.page.width / 2 end
    end
  end)
end }
```
