function result = get_video_data(video)
% Convert a pyuda video and its frames into MATLAB structures.
  result = public_fields(video);
  frames = video.frames;
  if length(frames) == 0
    result.frames = struct([]);
  else
    for index = length(frames):-1:1
      result.frames(index) = public_fields(frames{index});
    end
  end
end

function result = public_fields(object)
  result = struct;
  fields = py.vars(object);
  names = cell(py.list(fields.keys()));
  for index = 1:numel(names)
    name = string(names{index});
    if name ~= "frames" && ~startsWith(name, "_")
      result.(name) = matpyuda.get_attribute_value(fields{names{index}});
    end
  end
end
