function result = get_video_data(pyobj)
% Convert a pyuda video or frame object into a MATLAB structure.
  result = struct;
  atts = fieldnames(pyobj);
  protected_fields = ["frames"];
  for i = 1: numel(atts)
    if any(strcmp(protected_fields, atts(i)))
      continue
    end
    name = atts{i};
  %  disp(name);
    value = pyobj.(name);
    result.(name) = matpyuda.get_attribute_value(value);
  end
  if py.hasattr(pyobj, "n_frames")
    for i = length(pyobj.frames):-1:1
      result.frames(i) = matpyuda.get_video_data(pyobj.frames{i});
    end
  end
end
