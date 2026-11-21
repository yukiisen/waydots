require("mason").setup()
require("mason-lspconfig").setup({})
require("fzf-lua").setup({})

require('nvim-treesitter').setup({})

vim.api.nvim_create_autocmd('FileType', {
  callback = function()
      pcall(vim.treesitter.start)
  end,
})

require("blink.cmp").setup({
    keymap = {
        preset = "default",

        ['<CR>'] = { "select_and_accept", "fallback" },
        ["<Up>"] = { "select_prev", "fallback" },
        ["<Down>"] = { "select_next", "fallback" },
    },

    appearance = {
        nerd_font_variant = "mono",
    },

    completion = {
        documentation = {
            auto_show = true,
        },
    },

    sources = {
        default = { "lsp", "path", "buffer" },
    },
})

pcall(function()
    require("blink.cmp").build():wait(20000)
end)

require("mini.pairs").setup()

require("presence").setup({
    auto_update = true,
    neovim_image_text = "Hentai communist",
    main_image = "file",
})

require("smear_cursor").setup({
    stiffness = 0.8,
    trailing_stiffness = 0.5,
})

vim.api.nvim_create_autocmd("User", {
    pattern = "TSUpdate",
    callback = function()
        require("nvim-treesitter.parsers").crystal = {
            install_info = {
                url = "https://github.com/crystal-lang-tools/tree-sitter-crystal",
                revision = "main",
                queries = "queries/neovim",
            },
        }
    end,
})
