function result = get_structured_data(node)
% Convert a pyuda tree without invoking its interactive object display.
  result = struct;
  fields = py.vars(node);
  names = cell(py.list(fields.keys()));
  for index = 1:numel(names)
    name = string(names{index});
    if ~startsWith(name, "_")
      result.(name) = matpyuda.get_attribute_value(fields{names{index}});
    end
  end
  result.name = string(node.name);

  children = node.children;
  if length(children) == 0
    result.children = [];
    return
  end

  entries = dictionary;
  for index = 1:length(children)
    child = matpyuda.get_structured_data(children{index});
    key = child.name;
    suffix = 2;
    while index > 1 && isKey(entries, key)
      key = child.name + "_" + suffix;
      suffix = suffix + 1;
    end
    entries(key) = child;
  end
  result.children = entries;
end
