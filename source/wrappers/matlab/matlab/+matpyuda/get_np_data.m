function data = get_np_data(np_data)
% Convert a NumPy array while preserving its numeric type and shape.
  if np_data.dtype == py.numpy.float32
      data = get_np_data_item(np_data, @single);
  elseif np_data.dtype == py.numpy.float64
      data = get_np_data_item(np_data, @double);
  elseif np_data.dtype == py.numpy.bool_
      data = get_np_data_item(np_data, @logical);
  elseif np_data.dtype == py.numpy.int8
      data = get_np_data_item(np_data, @int8);
  elseif np_data.dtype == py.numpy.int16
      data = get_np_data_item(np_data, @int16);
  elseif np_data.dtype == py.numpy.int32
      data = get_np_data_item(np_data, @int32);
  elseif np_data.dtype == py.numpy.int64
      data = get_np_data_item(np_data, @int64);
  elseif np_data.dtype == py.numpy.uint8
      data = get_np_data_item(np_data, @uint8);
  elseif np_data.dtype == py.numpy.uint16 
      data = get_np_data_item(np_data, @uint16);
  elseif np_data.dtype == py.numpy.uint32
      data = get_np_data_item(np_data, @uint32);
  elseif np_data.dtype == py.numpy.uint64
      data = get_np_data_item(np_data, @uint64);
  elseif np_data.dtype == py.numpy.complex64 || ...
      np_data.dtype == py.numpy.complex128
      data = get_np_data_item(np_data, @double);
  elseif np_data.dtype.type == py.type(py.numpy.str_)
    data = string(np_data.tolist());
  else
     t_str = string(py.str(np_data.dtype));
     ME = MException("matpyuda:get_np_data:TypeNotImplemented", ...
       "NumPy datatype %s is not implemented.", t_str);
     throw(ME)
  end
end

function result = get_python_array_type_from_matlab_type_function(type_function)
  switch class(type_function(1))
    case 'logical'
      result = 'B';
    case 'single'
      result = 'f';
    case 'double'
      result = 'd';
    case 'int8'
      result = 'b';
    case 'int16'
      result = 'h';
    case 'int32'
      result = 'i';
    case 'int64'
      result = 'q';
    case 'uint8'
      result = 'B';
    case 'uint16'
      result = 'H';
    case 'uint32'
      result = 'I';
    case 'uint64'
      result = 'Q';
    otherwise
      tfunction_string = strip(formattedDisplayText(type_function));
      ME = MException("matpyuda:get_np_data:TypeNotImplemented", ...
        "MATLAB datatype %s is not implemented.", tfunction_string);
      throw(ME); 
  end
end

function data = get_np_data_item(np_data, type_func)
  try
    data = type_func(np_data);
  catch ME
    if (strcmp(ME.identifier, 'MATLAB:invalidConversion'))
      type_option = get_python_array_type_from_matlab_type_function(type_func);
      flat_data = np_data.flatten(pyargs("order", "F"));
      data = type_func(py.array.array(type_option, flat_data));
      shape = int32(np_data.shape);
      if (length(shape) > 1)
        data = reshape(data, shape);
      end
    else
      throw(ME)
    end
  end
end
