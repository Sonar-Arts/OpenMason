local opened = {}

mason.on("projectOpened", function(project) opened[#opened + 1] = project.name end)

mason.command("hello.greet", function()
  local settings = mason.settings.get { page = "hello" }
  local target = mason.target.active()
  mason.editor.status { text = ("hello "):rep(settings.times) .. settings.name .. " from " .. target.name
    .. " (" .. #opened .. ")" }
end)
