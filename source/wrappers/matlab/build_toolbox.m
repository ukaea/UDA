function artifact = build_toolbox(output_dir, version)
%BUILD_TOOLBOX Package the core UDA MATLAB sources as a MATLAB add-on.
  wrapper = fileparts(mfilename('fullpath'));
  if nargin == 0
    output_dir = fullfile(pwd, "dist");
  end
  if nargin < 2
    version = release_version(wrapper);
  end
  version = string(version);
  if ~isscalar(version) || isempty(regexp(char(version), '^[0-9]+\.[0-9]+\.[0-9]+$', 'once'))
    error("matpyuda:InvalidToolboxVersion", "Supply a UDA release version in X.Y.Z format.");
  end
  if ~isfolder(output_dir)
    mkdir(output_dir);
  end

  source = fullfile(wrapper, "matlab");
  % This identifier is shared with dependent MATLAB add-ons across releases.
  options = matlab.addons.toolbox.ToolboxOptions(source, ...
    "e7e7919d-c7bd-405f-897a-2d61fbebcfed");
  options.ToolboxName = "UDA MATLAB Wrapper";
  options.ToolboxVersion = version;
  options.MinimumMatlabRelease = "R2023a";
  options.ToolboxMatlabPath = {'.'};
  files = dir(fullfile(source, "+matpyuda", "*.m"));
  guide = fullfile(source, "doc", "GettingStarted.m");
  licence = fullfile(source, "LICENCE.txt");
  options.ToolboxFiles = [string(fullfile({files.folder}, {files.name})), guide, licence];
  options.ToolboxGettingStartedGuide = guide;
  artifact = fullfile(output_dir, "matpyuda-" + version + ".mltbx");
  options.OutputFile = artifact;
  matlab.addons.toolbox.packageToolbox(options);
end

function version = release_version(wrapper)
  root = fileparts(fileparts(fileparts(wrapper)));
  previous = cd(root);
  restore = onCleanup(@() cd(previous));
  [status, tag] = system(['git describe --tags --abbrev=0 ' ...
    '--match "[0-9]*.[0-9]*.[0-9]*" --match "v[0-9]*.[0-9]*.[0-9]*"']);
  if status ~= 0
    error("matpyuda:MissingToolboxVersion", ...
      "Fetch the UDA release tags or pass the version to build_toolbox.");
  end
  version = regexprep(strtrim(tag), '^v', '');
end
