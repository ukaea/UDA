function artifact = build_toolbox(output_dir)
%BUILD_TOOLBOX Package the core UDA MATLAB sources as a MATLAB add-on.
  wrapper = fileparts(mfilename('fullpath'));
  if nargin == 0
    output_dir = fullfile(pwd, "dist");
  end
  if ~isfolder(output_dir)
    mkdir(output_dir);
  end

  config = fileread(fullfile(wrapper, "pyproject.toml"));
  version = regexp(config, '(?m)^version = "([^"]+)"\r?$', 'tokens', 'once');
  version = string(version{1});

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
