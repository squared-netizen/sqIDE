# nvim-tree: a file tree for neovim (nvim-tree.lua, GPL-3.0), the first of
# neovim's plugins pkg installs: :NvimTreeToggle shows it. Lua (nothing is
# compiled), loaded by sqterm's plugin manager (nvim-sq, which it needs)
# with the options in ~/.config/nvim/sq-plugins.lua, as sq-plugin.lua here
# says.
#
#   share/nvim/site/pack/sq/opt/nvim-tree/
#
# A git source (GitHub's tag archives are not a published file with a
# sha256): the tag's commit is in packages/sources.lock.

version=1.20.0
license="GPL-3.0"
git=https://github.com/nvim-tree/nvim-tree.lua
tag=v$version
file=
top=
depends=
bundled=no
keep="share/nvim/site/pack/sq/opt/nvim-tree share/licenses/nvim-tree"

recipe_build() {
  local to=$dest$SQ_PREFIX/share/nvim/site/pack/sq/opt/nvim-tree
  mkdir -p "$to" "$dest$SQ_PREFIX/share/licenses/nvim-tree"
  cp -R lua plugin doc "$to/"
  cp "$ROOT/packages/nvim-tree/sq-plugin.lua" "$to/"
  cp LICENSE "$dest$SQ_PREFIX/share/licenses/nvim-tree/LICENSE"
}
