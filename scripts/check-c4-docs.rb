require 'base64'
require 'json'
require 'yaml'

site = File.expand_path(ARGV.fetch(0))
config = YAML.load_file(File.join(__dir__, '../docs/_config.yml'))
# A build with an extra Jekyll config (the develop preview) has its own baseurl.
extra = ENV['DOCS_EXTRA_CONFIG'].to_s
config.merge!(YAML.load_file(extra)) unless extra.empty?
explorer_url = "#{config.fetch('baseurl')}/architecture/model/"
architecture = File.join(site, 'architecture')
explorer = File.join(architecture, 'model')

File.read(File.join(explorer, 'index.html'))
script = File.read(File.join(explorer, 'workspace.js'))
payload = script[/const jsonAsString = '([^']+)'/, 1]
abort 'Missing workspace payload in the static C4 explorer' unless payload

views = JSON.parse(Base64.strict_decode64(payload)).fetch('views')
filter_bases = views.fetch('filteredViews', []).map { |view| view.fetch('baseViewKey') }
view_keys = views.values.grep(Array).flatten.map { |view| view['key'] }.compact
published = (view_keys - filter_bases).sort

link_pattern = /href="#{Regexp.escape(explorer_url)}#([^"]+)"/
landing = File.read(File.join(architecture, 'index.html'))
abort 'Architecture landing page must link to SystemContext' unless landing.scan(link_pattern).flatten.include?('SystemContext')

pages = {
  'view index' => ['views'],
  'guided tour' => %w[overview requests code-map],
}
pages.each do |name, paths|
  links = paths.flat_map do |path|
    File.read(File.join(architecture, path, 'index.html')).scan(link_pattern).flatten
  end.uniq.sort
  missing = published - links
  unknown = links - published
  next if missing.empty? && unknown.empty?

  abort "#{name} and workspace disagree. Missing: #{missing.join(', ')}. Unknown: #{unknown.join(', ')}."
end
puts "Verified the explorer and all #{published.size} published C4 views in the guide and index."
