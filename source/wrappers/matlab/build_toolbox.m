function artifact = build_toolbox(output_dir, version)
%BUILD_TOOLBOX Package the core UDA MATLAB sources as a MATLAB add-on.
  wrapper = fileparts(mfilename('fullpath'));
  if nargin == 0
    output_dir = fullfile(pwd, "dist");
  end
  if nargin < 2
    [version, label] = release_version(wrapper);
  else
    label = string(version);
  end
  version = string(version);
  if ~isscalar(version) || isempty(regexp(char(version), '^[0-9]+\.[0-9]+\.[0-9]+(\.[0-9]+)?$', 'once'))
    error("matpyuda:InvalidToolboxVersion", "Supply a UDA version in X.Y.Z or X.Y.Z.N format.");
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
  files = [dir(fullfile(source, "+matpyuda", "*.m")); ...
    dir(fullfile(source, "+matpyuda", "private", "*.m"))];
  guide = fullfile(source, "doc", "GettingStarted.m");
  licence = fullfile(source, "LICENCE.txt");
  options.ToolboxFiles = [string(fullfile({files.folder}, {files.name})), guide, licence];
  % The setter checks each path entry against ToolboxFiles, so set it after
  % them and as an absolute path: source is the parent of +matpyuda.
  options.ToolboxMatlabPath = string(source);
  options.ToolboxGettingStartedGuide = guide;
  artifact = fullfile(output_dir, "matpyuda-" + label + ".mltbx");
  options.OutputFile = artifact;
  matlab.addons.toolbox.packageToolbox(options);
end

function [version, label] = release_version(wrapper)
  % Match the CMake project version: X.Y.Z at a release tag, and X.Y.Z.N for a
  % build N commits after it, so a development toolbox is not versioned as the
  % release it follows. A toolbox version must be numeric, so only the label, used in the
  % file name, shows a release candidate: 2.10.1rc1, or 2.10.1rc1.N.
  root = fileparts(fileparts(fileparts(wrapper)));
  previous = cd(root);
  restore = onCleanup(@() cd(previous));
  [status, described] = system(['git describe --tags --long ' ...
    '--match "[0-9]*.[0-9]*.[0-9]*" --match "v[0-9]*.[0-9]*.[0-9]*"']);
  if status ~= 0
    error("matpyuda:MissingToolboxVersion", ...
      "Fetch the UDA release tags or pass the version to build_toolbox.");
  end
  parts = regexp(strtrim(described), '^v?(\d+\.\d+\.\d+)((?:-?rc\d+)?)-(\d+)-g', 'tokens', 'once');
  if isempty(parts)
    error("matpyuda:MissingToolboxVersion", ...
      "Unexpected git describe output: %s", strtrim(described));
  end
  version = string(parts{1});
  label = version + strrep(parts{2}, '-', '');
  if parts{3} ~= "0"
    version = version + "." + parts{3};
    label = label + "." + parts{3};
  end
end
