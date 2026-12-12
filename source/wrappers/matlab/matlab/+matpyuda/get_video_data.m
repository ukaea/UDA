function result = get_video_data(video)
% Convert a pyuda video and its frames into MATLAB structures.
  result = attribute_struct(video, ["_tree", "frames"], "frames");
  frames = video.frames;
  if length(frames) == 0
    result.frames = struct([]);
  else
    for index = length(frames):-1:1
      result.frames(index) = attribute_struct(frames{index}, "_tree", string.empty);
    end
  end
end
