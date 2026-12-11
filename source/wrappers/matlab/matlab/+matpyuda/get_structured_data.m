function result = get_structured_data(node)
% Convert a pyuda tree without invoking its interactive object display.
%   RESULT.children is a struct with one field per child, so a child is read
%   as RESULT.children.<name>. Field names are valid, unique MATLAB names;
%   RESULT.child_names holds the original child names in the same order.
  internal = ["_cnode", "_children", "_name", "_imported_attrs"];
  reserved = ["name", "children", "child_names"];
  result = attribute_struct(node, internal, reserved);
  result.name = string(node.name);

  children = node.children;
  if length(children) == 0
    result.children = [];
    result.child_names = strings(1, 0);
    return
  end

  converted = cell(1, length(children));
  original = strings(1, length(children));
  for index = 1:length(children)
    converted{index} = matpyuda.get_structured_data(children{index});
    original(index) = converted{index}.name;
  end
  names = matlab.lang.makeValidName(cellstr(original));
  names = matlab.lang.makeUniqueStrings(names, {}, namelengthmax);

  entries = struct;
  for index = 1:numel(names)
    entries.(names{index}) = converted{index};
  end
  result.children = entries;
  result.child_names = original;
end
