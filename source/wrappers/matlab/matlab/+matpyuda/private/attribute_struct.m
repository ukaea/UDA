function result = attribute_struct(object, internal, reserved)
%ATTRIBUTE_STRUCT Convert a Python object's data attributes to a struct.
%   INTERNAL lists attribute names that Python owns and are skipped. Any other
%   attribute is kept, including names that start with "_". Names are made
%   valid and unique, and never collide with the RESERVED field names.
  fields = py.vars(object);
  keys = cell(py.list(fields.keys()));
  names = cellfun(@char, keys, 'UniformOutput', false);
  keep = ~ismember(names, cellstr(internal));
  keys = keys(keep);
  names = matlab.lang.makeValidName(names(keep));
  names = matlab.lang.makeUniqueStrings(names, cellstr(reserved), namelengthmax);
  result = struct;
  for index = 1:numel(keys)
    result.(names{index}) = matpyuda.get_attribute_value(fields{keys{index}});
  end
end
