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
    case 'py.bytes'
      data = uint8(value);
    case {'py.list', 'py.tuple'}
      data = unpack_python_sequence(value);
    case 'py.dict'
      data = unpack_python_dictionary(value);
    case 'py.float'
      data = double(value);
    case 'py.int'
      data = get_py_int(value);
    otherwise
      try
        data = matpyuda.get_np_data(value);
      catch exception
        conversion_error = MException( ...
          "matpyuda:get_attribute_value:TypeNotImplemented", ...
          "Python datatype %s is not implemented.", value_class);
        conversion_error = addCause(conversion_error, exception);
        throw(conversion_error)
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
  elseif all(cellfun(@(item) isnumeric(item) && isscalar(item), converted))
    try
      data = [converted{:}];
    catch
      data = converted;
    end
  elseif all(cellfun(@(item) islogical(item) && isscalar(item), converted))
    data = [converted{:}];
  else
    data = converted;
  end
end

function data = unpack_python_dictionary(value)
  data = struct(value);
  names = fieldnames(data);
  for i = 1:numel(names)
    name = names{i};
    data.(name) = matpyuda.get_attribute_value(value{name});
  end
end

% seems that depending on whether system/ matlab is 32 bit or 64 bit only one of these will work
function i = get_py_int(pyval)
  try
    i = int32(pyval);
  catch ME
    i = int64(pyval);
  end
end

