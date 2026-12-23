function data = get_attribute_value(value)
% Convert a scalar or container returned by Python into a MATLAB value.
  value_class = class(value);
  switch value_class
    case {'logical', 'int8', 'int16', 'int32', 'int64', ...
          'uint8', 'uint16', 'uint32', 'uint64', 'single', 'double', ...
          'char', 'string'}
      data = value;
    case 'py.NoneType'
      data = [];
    case 'py.bool'
      data = logical(value);
    case 'py.str'
      data = string(value);
    case {'py.bytes', 'py.bytearray', 'py.numpy.bytes_'}
      data = uint8(py.bytes(value));
    case 'py.pyuda._structured.StructuredData'
      data = matpyuda.get_structured_data(value);
    case {'py.list', 'py.tuple'}
      data = unpack_python_sequence(value);
    case 'py.dict'
      data = unpack_python_dictionary(value);
    case 'py.float'
      data = double(value);
    case 'py.int'
      data = get_py_int(value);
    otherwise
      if startsWith(value_class, "py.numpy.")
        data = matpyuda.get_np_data(value);
      else
        error("matpyuda:UnsupportedPythonType", ...
          "Unsupported Python type: %s", value_class);
      end
  end
end

function data = unpack_python_sequence(value)
  n_items = length(value);
  if n_items == 0
    data = [];
    return
  end

  converted = cell(1, n_items);
  for i = 1:n_items
    converted{i} = matpyuda.get_attribute_value(value{i});
  end

  if all(cellfun(@(item) isstring(item) && isscalar(item), converted))
    data = [converted{:}];
  elseif all(cellfun(@(item) (isnumeric(item) || islogical(item)) ...
      && isscalar(item) && strcmp(class(item), class(converted{1})), converted))
    data = [converted{:}];
  else
    data = converted;
  end
end

function data = unpack_python_dictionary(value)
  data = struct;
  keys = cell(py.list(value.keys()));
  names = cellfun(@char, keys, 'UniformOutput', false);
  names = matlab.lang.makeUniqueStrings(matlab.lang.makeValidName(names), {}, namelengthmax);
  for i = 1:numel(keys)
    data.(names{i}) = matpyuda.get_attribute_value(value{keys{i}});
  end
end

function i = get_py_int(pyval)
  % Integers are always int64, so a field keeps its type whatever its value.
  % Values above intmax('int64') are uint64.
  if py.operator.le(py.int(intmin('int64')), pyval) && py.operator.le(pyval, py.int(intmax('int64')))
    i = int64(pyval);
  elseif py.operator.lt(py.int(0), pyval) && py.operator.le(pyval, py.int(intmax('uint64')))
    i = uint64(pyval);
  else
    error("matpyuda:IntegerOutOfRange", "Python integer exceeds the MATLAB integer range.");
  end
end
